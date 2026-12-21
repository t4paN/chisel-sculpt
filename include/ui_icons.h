#pragma once
#include "imgui.h"

// The modern skin's icon set (the 24 px stroke icons from the UI handoff's
// icons-vector/), drawn as vector paths straight into an ImDrawList — no atlas
// texture, so it is identical on the GL, native WebGPU and web builds and stays
// crisp at any size. Path data is copied verbatim from the SVGs; see ui_icons.cpp.
enum class Icon {
    BrushDraw, BrushClay, BrushInflate, BrushCrease, BrushPinch, BrushMove,
    BrushLimb, BrushPose, BrushSmooth, BrushMask,
    ModeSculpt, ModeInsert, ModeSelect, ModePaint,
    ViewMirrorX, ViewPaintShow, ViewPaintHide,
    UiShortcuts, UiMenu,
    CmdUndo, CmdRedo, CmdLevelDown, CmdLevelUp, CmdSave, CmdSaveCopy, CmdOpen,
    CmdExport, CmdMerge,
    UiFullscreen, UiFullscreenExit,   // web only (a browser tab's one way to drop its bars)
    PaintBucket, PaintPicker,         // the paint dock's fill bucket and colour picker
    ModeRetopo,                       // a quad grid bent over a form
    RetopoPencil, RetopoCut, UiTrash, // mode 0's draw and cut tools; delete in lists
    RetopoErase,                      // mode 0's eraser
    RetopoWand,                       // mode 0's wand (hole fills)
    ModeUv,                           // UV mode: a checkered square
    RetopoContour,                    // mode 0's contours (rings round a limb)
    UvSeamMark, UvSeamCut, UvSeamWeld, // UV mode: mark seams (a chalk line), cut them (scissors), weld them (stitches)
    BrushStipple,                     // Stipple brush: a scatter of dots
    PaintBlend,                       // paint Blend: a yin-yang
    RetopoPoints,                     // retopo's points (click four, a quad)
    ShapeSphere, ShapeCylinder,       // Object mode's insert shapes (the box is ModeInsert)
    ObjScale, ObjRotate,              // Object mode's Scale and Rotate tools
    BrushClip,                        // Clip curve: a ball cut flat along a line
    CmdDyntopo,                       // the top bar's dynamic topology switch: a quad cell, one quarter split again
    CmdMinus, CmdPlus,                // the top bar's subdivision stepper: a plain - and +
    ShapeTorus, ShapePyramid,         // the insert shapes added for 0.5.0
    RetopoPatch,                      // Retopo's partial quad retopo: a quad grid inside a dashed (masked) box
    // The file dialogs' toolbar and Places pane (vector only: no pixel versions, the
    // dialogs draw these on every skin).
    NavBack, NavForward, NavUp, NewFolder,
    PlaceHome, PlaceDesktop, PlaceDocuments, PlaceDownloads, PlacePictures,
    PlaceDrive, PlaceBookmark, PlaceRecent,
    Count
};

// Draw `icon` centred on `center`, `size` px square (the 24-unit grid scaled to it).
// `stroke` is in grid units (the set is drawn at 1.75).
void draw_icon(ImDrawList* dl, Icon icon, ImVec2 center, float size, ImU32 col,
               float stroke = 1.75f);

// The Paint mode button's droplet, in place of the ModePaint icon: the outline alone, the
// colour wheel running round it. `turn` is how far round it has gone (1 = once). `lit`: on
// the active tile, so a dark edge keeps the hues nearest the tile's colour visible.
void draw_droplet_swirl(ImDrawList* dl, ImVec2 center, float size, float turn, bool lit);
void draw_pixel_droplet_swirl(ImDrawList* dl, ImVec2 center, float scale, float turn, bool lit);

// The DOS skin's 16x16 one-bit version of the same icon, `scale` whole screen
// pixels per icon pixel (2 = 32 px), snapped to the pixel grid.
void draw_pixel_icon(ImDrawList* dl, Icon icon, ImVec2 center, float scale, ImU32 col);
