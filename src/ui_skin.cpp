#include "ui_skin.h"
#include "kit_library.h"
#include "settings.h"
#include "session_files.h"
#include "recorder.h"
#include "sdf.h"
#include "ui_icons.h"
#include "ui_backdrop.h"
#include "input.h"
#include "brush_alpha.h"
#include "imgui.h"
#include "imgui_internal.h"   // ShadeVertsLinearColorGradientKeepAlpha
#include "ui_fonts_generated.h"
#include "retopo.h"
#include "uv_unwrap.h"
#include <algorithm>
#include <functional>
#include <cctype>
#include <cstdarg>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

// Layout, tokens and motion follow the handoff's board F (default skin) and G
// (material dial + springs) — HANDOFF.md sections 5 and 6. Sizes are in window
// pixels, like the rest of the UI (DisplayFramebufferScale is pinned to 1).

// The brush ring's tint from hardness (renderer.cpp). Declared here rather than by
// pulling in renderer.h and its GPU headers for one function.
void brush_cursor_rgb(float hardness, float* out);

namespace {

// ---- Tokens ------------------------------------------------------------------
// Set per skin by set_theme(): the modern values below, or the CGA ones.
ImU32 kText, kTextRail, kMuted, kDim, kStatus, kAccent, kAccentHi, kAccentLo, kTint,
      kTintText, kBrush, kUnsaved, kAlert, kDivider, kDividerLo, kBorder, kTipBg, kBadge;

// CGA 16-colour palette (same values as `namespace cga` in ui_overlay.cpp).
namespace cga {
constexpr ImU32 black = IM_COL32(0x00, 0x00, 0x00, 255), blue = IM_COL32(0x00, 0x00, 0xAA, 255);
constexpr ImU32 light_gray = IM_COL32(0xAA, 0xAA, 0xAA, 255), dark_gray = IM_COL32(0x55, 0x55, 0x55, 255);
constexpr ImU32 light_green = IM_COL32(0x55, 0xFF, 0x55, 255), light_cyan = IM_COL32(0x55, 0xFF, 0xFF, 255);
constexpr ImU32 light_red = IM_COL32(0xFF, 0x55, 0x55, 255), light_magenta = IM_COL32(0xFF, 0x55, 0xFF, 255);
constexpr ImU32 yellow = IM_COL32(0xFF, 0xFF, 0x55, 255), white = IM_COL32(0xFF, 0xFF, 0xFF, 255);
}

bool g_dos = false;   // the DOS skin is active (theme + primitives switch on it)
bool g_y2k = false;   // the Y2K skin is active (own layout; shares popups, toasts, menu)

// Y2K palette (board E).
namespace y2k {
constexpr ImU32 text = IM_COL32(0xE6, 0xE6, 0xE6, 255), muted = IM_COL32(0x9C, 0x9C, 0xA2, 255);
constexpr ImU32 label = IM_COL32(0xBD, 0xBD, 0xC2, 255), edge = IM_COL32(0x14, 0x14, 0x16, 255);
constexpr ImU32 well = IM_COL32(0x1D, 0x1D, 0x20, 255), orange = IM_COL32(0xF2, 0x8C, 0x28, 255);
constexpr ImU32 orange_hi = IM_COL32(0xFF, 0xC2, 0x66, 255), orange_lo = IM_COL32(0xD4, 0x6F, 0x0E, 255);
constexpr ImU32 amber = IM_COL32(0xFF, 0xB3, 0x47, 255), value = IM_COL32(0xFF, 0xD0, 0x8A, 255);
constexpr ImU32 on_text = IM_COL32(0x2A, 0x15, 0x00, 255);
}

// Modern skin's accent (Appearance > Button colour). Index 0 is the original violet; the
// rest run round the colour wheel from it and back, all at about its weight, so the
// white icons and text on them read the same. Lighter and darker shades are derived.
struct Accent { int r, g, b; const char* name; };
// New colours go on the END (the index is what settings save); kAccentOrder lays the
// row out round the wheel. Mint is the user's own (their mouse's tail-light green): far
// lighter than the rest, so text on it gets less contrast than on the others.
constexpr int kAccentCount = 9;
const Accent kAccents[kAccentCount] = {
    {0x76, 0x50, 0xE0, "Violet"}, {0x0F, 0x6A, 0xB4, "Aegean"}, {0x34, 0x7F, 0xE4, "Azure"},
    {0x1E, 0x9A, 0xA6, "Teal"},   {0x2E, 0xA0, 0x6A, "Emerald"}, {0xD0, 0x4C, 0x96, "Rose"},
    {0xA8, 0x4C, 0xD8, "Orchid"}, {0xE0, 0x78, 0x2E, "Orange"},  {0x2E, 0xE6, 0x7A, "Mint"},
};
const int kAccentOrder[kAccentCount] = {0, 1, 2, 3, 8, 4, 7, 5, 6};
int g_accent = 0;   // which one the theme was last built with
// t = 0: the accent itself; 1: white; negative darkens toward black.
ImU32 accent_shade(float t, int alpha = 255) {
    const Accent& a = kAccents[g_accent];
    auto ch = [t](int c) { return (int)(t >= 0.0f ? c + (255 - c) * t : c * (1.0f + t) + 0.5f); };
    return IM_COL32(ch(a.r), ch(a.g), ch(a.b), alpha);
}

void set_theme(bool dos, bool y2k = false) {
    g_dos = dos;
    g_y2k = y2k;
    if (y2k) {
        // Only what shared code (toasts, slider HUD, popups, alpha picker) reads;
        // the shelves paint with namespace y2k directly.
        kText = kTextRail = y2k::text;
        kMuted = kStatus = kDim = y2k::muted;
        kAccent = kAccentHi = kAccentLo = y2k::orange;
        kTint = IM_COL32(0xF2, 0x8C, 0x28, 110);
        kTintText = y2k::amber;
        kBrush = y2k::orange;
        kUnsaved = y2k::amber;
        kAlert = IM_COL32(0xFF, 0x4A, 0x3D, 255);
        kDivider = kDividerLo = IM_COL32(0x55, 0x55, 0x5A, 255);
        kBorder = y2k::edge;
        kTipBg = IM_COL32(0xFF, 0xFF, 0xE1, 255);
        kBadge = IM_COL32(0x80, 0x80, 0x80, 255);
        return;
    }
    if (!dos) {
        kText      = IM_COL32(0xEC, 0xEA, 0xF2, 255);
        kTextRail  = IM_COL32(0xDA, 0xD7, 0xE3, 255);
        kMuted     = IM_COL32(0xA9, 0xA6, 0xB6, 255);
        kDim       = IM_COL32(0x9C, 0x99, 0xAA, 255);
        kStatus    = IM_COL32(0xC9, 0xC6, 0xD4, 255);
        kAccent    = accent_shade(0.0f);
        kAccentHi  = accent_shade(0.15f);
        kAccentLo  = accent_shade(-0.07f);
        kTint      = accent_shade(0.0f, 82);         // toggles that are on
        kTintText  = accent_shade(0.82f);
        kBrush     = IM_COL32(0xF5, 0x9E, 0x3B, 255);
        kUnsaved   = IM_COL32(0xF5, 0xB2, 0x6B, 255);
        kAlert     = IM_COL32(0xFF, 0x8A, 0x80, 255);
        kDivider   = IM_COL32(255, 255, 255, 31);
        kDividerLo = IM_COL32(255, 255, 255, 20);
        kBorder    = IM_COL32(255, 255, 255, 20);
        kTipBg     = IM_COL32(0x0E, 0x0E, 0x11, 245);
        kBadge     = IM_COL32(255, 255, 255, 46);
    } else {
        // Board D: yellow for names and headings, light cyan for the active tool and
        // key letters, light green for numbers, light magenta for mirror, light red for
        // unsaved, light gray for frames, blue + white border for tooltips.
        kText = kTextRail = cga::white;
        kMuted = kStatus = cga::light_gray;
        kDim = cga::dark_gray;
        kAccent = kAccentHi = kAccentLo = cga::light_cyan;
        kTint = cga::light_magenta;
        kTintText = cga::light_magenta;
        kBrush = cga::yellow;
        kUnsaved = kAlert = cga::light_red;
        kDivider = kDividerLo = cga::dark_gray;
        kBorder = cga::light_gray;
        kTipBg = cga::blue;
        kBadge = cga::light_gray;
    }
}

constexpr float kEdge      = 16.0f;   // screen margin
constexpr float kRailW     = 56.0f;
constexpr float kRailBtn   = 46.0f;
constexpr float kBarBtn    = 44.0f;

// Corner radius: the modern value, or square in DOS.
float rad(float r) { return g_dos ? 0.0f : r; }

ImU32 with_alpha(ImU32 c, float a) {
    int base = (int)((c >> IM_COL32_A_SHIFT) & 0xFF);
    int na = (int)(base * std::max(0.0f, std::min(1.0f, a)) + 0.5f);
    return (c & ~IM_COL32_A_MASK) | ((ImU32)na << IM_COL32_A_SHIFT);
}

// The outline of the row being worked on, in whichever layer list is up. It stays lit longer
// than it takes to fade down and back, so it reads as "on" with a breath in it, and never goes
// all the way out. ui_skin_breath_step carries it on while the app sleeps.
constexpr float kBreathLit = 1.2f, kBreathFade = 0.4f, kBreathRound = kBreathLit + 2.0f * kBreathFade;
constexpr float kBreathLow = 0.2f;
struct Breath {
    ImDrawList* dl = nullptr;   // the last built frame's, null = no such row in it
    int   v0 = 0, v1 = 0;       // the outline's vertices there
    ImU32 col = 0;
    float t = 0.0f, amp = 0.0f; // where in the round; how deep it fades (0 = steady)
} g_breath;

ImU32 breath_colour() {
    float k = 1.0f;
    if (g_breath.t > kBreathLit) {
        const float x = (g_breath.t - kBreathLit) / kBreathFade;   // 0 lit, 1 low, 2 lit again
        k -= g_breath.amp * (1.0f - kBreathLow) * (0.5f - 0.5f * std::cos(x * 3.14159265f));
    }
    return with_alpha(kAccent, k);
}

// ---- Fonts -----------------------------------------------------------------
ImFont* g_classic_font = nullptr;
ImFont* g_bitmap_font = nullptr;     // ChiselBitmap.ttf, Plex Mono merged for the rest
ImFont* g_fonts[4] = {nullptr, nullptr, nullptr, nullptr};
ImFont* g_y2k_font = nullptr;        // Verdana / DejaVu Sans / Plex Sans, see load
ImFont* g_y2k_bold = nullptr;
InputState::UiSkin g_active_skin = InputState::UiSkin::CLASSIC;
bool    g_style_ready = false;
ImVec4  g_theme_popup_bg;   // the active skin's PopupBg, untouched by pushes
ImGuiStyle g_classic_style;

bool bold(UiFont f) { return f == UiFont::SansSemibold || f == UiFont::MonoMedium; }

ImFont* F(UiFont f) {
    if (g_dos) return g_bitmap_font;
    if (g_y2k) return bold(f) ? g_y2k_bold : g_y2k_font;
    return g_fonts[(int)f];
}

// The bitmap font only stays crisp at whole multiples of its 8 px cell, so in DOS
// every size lands on 8 (badges, corner keys) or 16 (everything else). Verdana runs
// big and wide, so Y2K sets the shared code's sizes a notch smaller (board E: 11 px).
float px_for(float px) {
    if (g_dos) return px < 11.0f ? 8.0f : 16.0f;
    if (g_y2k) return std::max(9.0f, px - 2.0f);
    return px;
}

ImVec2 text_size(UiFont f, float px, const char* s) {
    ImFont* font = F(f);
    if (!font) return ImVec2(0, 0);
    ImVec2 sz = font->CalcTextSizeA(px_for(px), FLT_MAX, 0.0f, s);
    if (g_dos && bold(f)) sz.x += 2.0f;
    return sz;
}

void text_at(ImDrawList* dl, UiFont f, float px, ImVec2 pos, ImU32 col, const char* s) {
    ImVec2 p(std::floor(pos.x + 0.5f), std::floor(pos.y + 0.5f));
    dl->AddText(F(f), px_for(px), p, col, s);
    // No bold weight in the bitmap face: the HUD's trick, drawn twice 2 px apart.
    if (g_dos && bold(f)) dl->AddText(F(f), px_for(px), ImVec2(p.x + 2.0f, p.y), col, s);
}

// Names read as titles in DOS (board D: "DRAW", "CLAY").
const char* title_case(const char* s) {
    if (!g_dos) return s;
    static char buf[64];
    size_t i = 0;
    for (; s[i] && i < sizeof buf - 1; i++) buf[i] = (char)std::toupper((unsigned char)s[i]);
    buf[i] = '\0';
    return buf;
}

ImU32 title_col() { return g_dos ? cga::yellow : kText; }

// ---- Motion ----------------------------------------------------------------
// The Springy motion checkbox alone decides. It used to defer to the OS reduced-motion
// setting too, and a KDE animation speed of "instant" reaches Chrome as exactly that —
// so the web build sat still with the box ticked and only a grey hint to say why.
bool g_motion = true;   // resolved once per frame in draw_modern_ui

struct Spring { float x = 0.0f, v = 0.0f; bool init = false; };
std::unordered_map<ImGuiID, Spring> g_springs;

// Slightly under-damped spring toward `target`: the press squash and its overshoot
// on release (the board's cubic-bezier(.34,1.56,.64,1)), the menu pop and the
// readout bars. With motion off it snaps.
float spring(ImGuiID id, float target, float stiffness = 520.0f, float damping_ratio = 0.52f) {
    Spring& s = g_springs[id];
    if (!s.init || !g_motion) { s.x = target; s.v = 0.0f; s.init = true; return target; }
    float dt = std::min(ImGui::GetIO().DeltaTime, 1.0f / 30.0f);
    const float c = 2.0f * std::sqrt(stiffness) * damping_ratio;
    const int steps = 4;
    float h = dt / steps;
    for (int i = 0; i < steps; i++) {
        float a = -stiffness * (s.x - target) - c * s.v;
        s.v += a * h;
        s.x += s.v * h;
    }
    return s.x;
}
void spring_reset(ImGuiID id, float x) { Spring& s = g_springs[id]; s.x = x; s.v = 0; s.init = true; }
// A shove: adds velocity, so a spring resting at its target swings and settles back.
void spring_kick(ImGuiID id, float v) {
    Spring& s = g_springs[id];
    if (!s.init) { s.x = 0.0f; s.v = 0.0f; s.init = true; }
    s.v += v;
}

// Modern skin, tool options dock: whatever the pointer is over swells to 1.15x. The
// widgets there are partly ImGui's own (sliders, colour swatches, checkbox), which
// draw at a fixed size, so instead of resizing each one the vertices it just drew are
// scaled about its centre. The clip rect opens up for the item so the grown edge isn't
// cut by the panel; the hit area stays the item's real rect.
struct Grow { ImDrawList* dl; int v0; };
Grow grow_begin() {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::PushClipRect(ImVec2(0, 0), ImGui::GetIO().DisplaySize, false);
    return {dl, dl->VtxBuffer.Size};
}
void grow_end(const Grow& g, const char* id) {
    ImGui::PopClipRect();
    if (g_dos || g_y2k) return;
    const bool lit = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || ImGui::IsItemActive();
    const float s = spring(ImGui::GetID(id) ^ 0x6A09E667u, lit ? 1.15f : 1.0f, 720.0f);
    if (std::fabs(s - 1.0f) < 1e-3f) return;
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    for (int i = g.v0; i < g.dl->VtxBuffer.Size; i++) {
        ImVec2& p = g.dl->VtxBuffer[i].pos;
        p.x = c.x + (p.x - c.x) * s;
        p.y = c.y + (p.y - c.y) * s;
    }
}

// ---- Material ----------------------------------------------------------------
struct Material { float m, fill_a, rim, sheen; };
Material g_mat{0.45f, 0.62f, 0.19f, 0.066f};

// Touch-mode dock growth (see DockGrow below). While a dock is drawn, g_k scales
// everything its widgets lay out, g_dock_live = false makes them swallow presses,
// and g_dock_solid paints the panel opaque so a grown dock reads cleanly over the
// docks it now covers. All three are back to 1 / true / false between docks.
float g_k = 1.0f;
bool g_dock_live = true;
bool g_dock_solid = false;
bool g_any_dock_big = false;  // some dock is grown this frame (dock_hit / brush panel)

Material material_from(const InputState& in) {
    float m = std::max(0.0f, std::min(1.0f, in.ui_material / 100.0f));
    return Material{m, 0.32f + 0.66f * m, 0.07f + 0.22f * (1.0f - m), 0.12f * (1.0f - m)};
}

// One panel: soft drop shadow, the blurred backdrop, the tint, a top sheen fading
// out by 45 % of the height, a hairline border and a brighter top rim. Order
// matters: the backdrop is opaque, so it hides the part of the shadow beneath the
// panel exactly as CSS box-shadow would.
void panel_bg(ImDrawList* dl, ImVec2 a, ImVec2 b, float r) {
    const Material& mt = g_mat;
    if (b.x - a.x < 2.0f || b.y - a.y < 2.0f) return;
    if (g_y2k) {
        // A loose shelf: vertical brushed-gray gradient, dark edge, lit top line,
        // short soft shadow.
        r = std::min(r, 5.0f);
        dl->AddRectFilled(ImVec2(a.x + 1, a.y + 3), ImVec2(b.x + 3, b.y + 4), IM_COL32(0, 0, 0, 90), r);
        int v0 = dl->VtxBuffer.Size;
        dl->AddRectFilled(a, b, IM_COL32_WHITE, r);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, a, ImVec2(a.x, b.y),
                                                      IM_COL32(0x4E, 0x4E, 0x53, 255),
                                                      IM_COL32(0x38, 0x38, 0x3C, 255));
        dl->AddRect(a, b, y2k::edge, r);
        dl->AddLine(ImVec2(a.x + r, a.y + 1.5f), ImVec2(b.x - r, a.y + 1.5f), IM_COL32(255, 255, 255, 40));
        return;
    }
    if (g_dos) {
        // DOS frame: black box, 2 px light-gray border, hard 8 px drop shadow.
        a = ImVec2(std::floor(a.x), std::floor(a.y));
        b = ImVec2(std::floor(b.x), std::floor(b.y));
        dl->AddRectFilled(ImVec2(a.x + 8, a.y + 8), ImVec2(b.x + 8, b.y + 8), IM_COL32(0, 0, 0, 140));
        dl->AddRectFilled(a, b, cga::black);
        dl->AddRect(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), kBorder, 0.0f, 0, 2.0f);
        return;
    }
    for (int i = 1; i <= 4; i++) {
        float e = (float)i * 3.0f;
        dl->AddRectFilled(ImVec2(a.x - e, a.y - e + 6.0f), ImVec2(b.x + e, b.y + e + 6.0f),
                          IM_COL32(0, 0, 0, 13), r + e);
    }
    if (g_dock_solid) {
        // A grown dock: no glass. The blurred backdrop only holds the scene, not the
        // docks beneath, so they'd show through the tint — fill it outright instead.
        dl->AddRectFilled(a, b, IM_COL32(30, 30, 34, 255), r);
    } else {
        if (ui_backdrop::available()) {
            ImVec2 uv0, uv1;
            ui_backdrop::uv_for(a, b, &uv0, &uv1);
            dl->AddImageRounded(ui_backdrop::texture(), a, b, uv0, uv1, IM_COL32_WHITE, r);
        }
        dl->AddRectFilled(a, b, IM_COL32(20, 20, 24, (int)(mt.fill_a * 255.0f + 0.5f)), r);
    }
    if (mt.sheen > 0.004f) {
        int v0 = dl->VtxBuffer.Size;
        dl->AddRectFilled(a, b, IM_COL32_WHITE, r);
        int v1 = dl->VtxBuffer.Size;
        float span = (b.y - a.y) * 0.45f;
        for (int i = v0; i < v1; i++) {
            ImDrawVert& v = dl->VtxBuffer[i];
            float t = std::max(0.0f, std::min(1.0f, (v.pos.y - a.y) / span));
            int base = (int)((v.col >> IM_COL32_A_SHIFT) & 0xFF);      // AA fringe < 255
            int al = (int)(base * mt.sheen * (1.0f - t) + 0.5f);
            v.col = (v.col & ~IM_COL32_A_MASK) | ((ImU32)al << IM_COL32_A_SHIFT);
        }
    }
    dl->AddRect(a, b, kBorder, r, 0, 1.0f);
    // Rim: the border again, brighter, clipped to the top edge.
    dl->PushClipRect(a, ImVec2(b.x, a.y + std::max(2.0f, r * 0.6f)), true);
    dl->AddRect(a, b, IM_COL32(255, 255, 255, (int)(mt.rim * 255.0f)), r, 0, 1.0f);
    dl->PopClipRect();
}

// Paint the panel under the current window (pos/size are last frame's for an
// auto-resizing window — the usual one-frame lag the islands already live with).
void window_panel(float r) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize();
    dl->PushClipRectFullScreen();
    panel_bg(dl, p, ImVec2(p.x + s.x, p.y + s.y), r);
    dl->PopClipRect();
}

const ImGuiWindowFlags kPanelFlags =
    ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
    ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_AlwaysAutoResize |
    ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings |
    ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;

bool begin_panel(const char* name, ImVec2 pos, ImVec2 pivot, ImVec2 pad, float gap, float r) {
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always, pivot);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, pad);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    bool open = ImGui::Begin(name, nullptr, kPanelFlags);
    window_panel(r);
    return open;
}
void end_panel() { ImGui::End(); ImGui::PopStyleVar(2); }

// ---- Touch-mode dock growth ----------------------------------------------------
// On a phone the docks are small for a finger, so in touch mode each one works like
// the brush panel: the first tap only grows it (to kDockGrow, or as much as fits the
// screen) and its buttons ignore that tap; once grown its buttons work; a tap
// anywhere outside shrinks it again. A grown dock is opaque, sits on top of the
// others, and holds the mouse so the closing tap never lands on the model as a dab.
// Layout that hangs off a dock (the rail under the modes, the modifier buttons under
// the rail) uses its REST size, so growing one dock never shoves the others around.
//
// Usage per dock:  dock_pre(d) → begin_panel(…, scaled by g_k) → dock_hit(d) →
//                  widgets → dock_post(d) → end_panel()
constexpr float kDockGrow = 2.0f;

struct DockGrow {
    bool big = false;      // grown
    bool armed = false;    // the current press started on the grown dock: buttons live
    float max_k = kDockGrow;
    ImVec2 rest{0, 0};     // last size seen while not grown
    int small_frames = 0;  // frames since it last shrank (auto-resize lags a frame)
};

void dock_pre(DockGrow& d, bool touch) {
    if (!touch) d.big = d.armed = false;
    float k = 1.0f;
    if (d.big && d.rest.x > 0.0f) {
        // As big as asked, but never past the screen's edges.
        const ImVec2 disp = ImGui::GetIO().DisplaySize;
        k = std::min({d.max_k, (disp.x - 2.0f * kEdge) / d.rest.x, (disp.y - 2.0f * kEdge) / d.rest.y});
        k = std::max(1.0f, k);
    }
    g_k = k;
    g_dock_solid = d.big;
}

// Right after begin_panel, before any widget: decide this press's fate. `drop` = a panel
// hung under this dock (not a popup): a press on it isn't "outside" either.
void dock_hit(DockGrow& d, bool touch, const char* drop = nullptr) {
    g_dock_live = true;
    if (!touch) return;
    const ImGuiIO& io = ImGui::GetIO();
    // A press inside one of this dock's popups (the burger menu, the brush strip)
    // isn't "outside": leave the dock as it is while one is open.
    const bool popup = ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    const ImGuiWindow* hw = ImGui::GetCurrentContext()->HoveredWindow;
    const bool on_drop = drop && hw && hw == ImGui::FindWindowByName(drop);
    if (io.MouseClicked[0] && !popup && !on_drop) {
        const bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        const bool was = d.big;
        if (over) { d.armed = d.big; d.big = true; }   // small: this tap only grows it
        else      { d.big = d.armed = false; }
        if (d.big != was) {
            const ImVec2 p = ImGui::GetWindowPos(), s = ImGui::GetWindowSize();
            std::printf("[dock] %s %s (was %.0f,%.0f %.0fx%.0f)\n", ImGui::GetCurrentWindow()->Name,
                        d.big ? "grow" : "shrink", p.x, p.y, s.x, s.y);
        }
    }
    g_dock_live = d.big && d.armed;
    if (d.big) g_any_dock_big = true;
    if (d.big) {
        ImGui::SetNextFrameWantCaptureMouse(true);
        // Over the docks it now covers — but never over an open popup (the menu,
        // the brush strip), which ImGui keeps on top itself.
        if (!popup) ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    }
}

void dock_post(DockGrow& d) {
    d.small_frames = d.big ? 0 : d.small_frames + 1;
    if (d.small_frames > 2) d.rest = ImGui::GetWindowSize();
    g_k = 1.0f;
    g_dock_live = true;
    g_dock_solid = false;
}

// Ctrl on a Save button (or the File menu's Save) makes it Save As. The on-screen
// Ctrl of touch mode counts too.
static bool save_as_held(const InputState& in) { return ImGui::GetIO().KeyCtrl || in.touch_ctrl; }
static const char* const kSaveTip = "Save (press Ctrl for \"Save As\")";

// ---- Tooltip -----------------------------------------------------------------
enum class TipSide { Right, Below, Left };

// Name + key badge on the near-black chip from board A. Foreground draw list so it
// never fights the panels for z-order. Waits out ui_tip_due's delay like every note.
// `body`: the text is a note, not a name — DOS then skips its yellow upper-case title
// look (title_case also caps at 63 chars) and sizes the box to every line.
void tooltip(ImVec2 anchor_min, ImVec2 anchor_max, TipSide side, const char* name, const char* key,
             bool body = false) {
    if (!name || !ui_tip_due(anchor_min)) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float fs = 13.0f, ks = 11.0f, padx = 10.0f, pady = 7.0f;
    ImVec2 ns = text_size(UiFont::Sans, fs, name);
    ImVec2 kz = key ? text_size(UiFont::Mono, ks, key) : ImVec2(0, 0);
    float badge_w = key ? kz.x + 10.0f : 0.0f;
    float w = padx * 2 + ns.x + (key ? 10.0f + badge_w : 0.0f);
    float h = pady * 2 + std::max(ns.y, kz.y + 2.0f);
    ImVec2 p;
    if (side == TipSide::Right)
        p = ImVec2(anchor_max.x + 10.0f, (anchor_min.y + anchor_max.y) * 0.5f - h * 0.5f);
    else if (side == TipSide::Left)
        p = ImVec2(anchor_min.x - 10.0f - w, (anchor_min.y + anchor_max.y) * 0.5f - h * 0.5f);
    else
        p = ImVec2((anchor_min.x + anchor_max.x) * 0.5f - w * 0.5f, anchor_max.y + 10.0f);
    ImVec2 disp = ImGui::GetIO().DisplaySize;
    p.x = std::max(8.0f, std::min(p.x, disp.x - w - 8.0f));
    p.y = std::max(8.0f, std::min(p.y, disp.y - h - 8.0f));
    if (g_y2k) {
        // The period tooltip: pale yellow, 1 px black frame, black text, key in gray.
        p = ImVec2(std::floor(p.x), std::floor(p.y));
        ImVec2 n2 = text_size(UiFont::Sans, 13.0f, name);
        ImVec2 k2 = key ? text_size(UiFont::Sans, 13.0f, key) : ImVec2(0, 0);
        float W = 6.0f * 2 + n2.x + (key ? 8.0f + k2.x : 0.0f), Hh = 4.0f * 2 + n2.y;
        if (side == TipSide::Left) p.x = std::floor(anchor_min.x - 8.0f - W);
        else if (side == TipSide::Right) p.y = std::floor((anchor_min.y + anchor_max.y - Hh) * 0.5f);
        dl->AddRectFilled(ImVec2(p.x + 2, p.y + 2), ImVec2(p.x + W + 2, p.y + Hh + 2), IM_COL32(0, 0, 0, 80));
        dl->AddRectFilled(p, ImVec2(p.x + W, p.y + Hh), kTipBg);
        dl->AddRect(p, ImVec2(p.x + W, p.y + Hh), IM_COL32(0, 0, 0, 255));
        text_at(dl, UiFont::Sans, 13.0f, ImVec2(p.x + 6, p.y + 4), IM_COL32(0, 0, 0, 255), name);
        if (key) text_at(dl, UiFont::Sans, 13.0f, ImVec2(p.x + 6 + n2.x + 8, p.y + 4),
                         IM_COL32(0x60, 0x60, 0x60, 255), key);
        return;
    }
    if (g_dos) {
        // Turbo-style help box: blue, white frame, hard shadow, yellow bold name,
        // light-cyan key.
        p = ImVec2(std::floor(p.x), std::floor(p.y));
        const char* nm = body ? name : title_case(name);
        const UiFont nf = body ? UiFont::Sans : UiFont::SansSemibold;
        ImVec2 n2 = text_size(nf, 16.0f, nm);
        ImVec2 k2 = key ? text_size(UiFont::Mono, 16.0f, key) : ImVec2(0, 0);
        float W = 12.0f * 2 + n2.x + (key ? 16.0f + k2.x : 0.0f);
        float Hh = 6.0f * 2 + std::max(16.0f, n2.y) + 4.0f;
        if (side == TipSide::Left) p.x = std::floor(anchor_min.x - 10.0f - W);
        p.x = std::max(8.0f, p.x);
        p.y = std::floor(std::max(8.0f, std::min(p.y, disp.y - Hh - 16.0f)));   // 8 px shadow
        dl->AddRectFilled(ImVec2(p.x + 8, p.y + 8), ImVec2(p.x + W + 8, p.y + Hh + 8), IM_COL32(0, 0, 0, 140));
        dl->AddRectFilled(p, ImVec2(p.x + W, p.y + Hh), cga::blue);
        dl->AddRect(ImVec2(p.x + 1, p.y + 1), ImVec2(p.x + W - 1, p.y + Hh - 1), cga::white, 0.0f, 0, 2.0f);
        text_at(dl, nf, 16.0f, ImVec2(p.x + 12, p.y + 8), body ? cga::white : cga::yellow, nm);
        if (key) text_at(dl, UiFont::Mono, 16.0f, ImVec2(p.x + 12 + n2.x + 16, p.y + 8), cga::light_cyan, key);
        return;
    }
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), kTipBg, 8.0f);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), IM_COL32(255, 255, 255, 31), 8.0f);
    text_at(dl, UiFont::Sans, fs, ImVec2(p.x + padx, p.y + (h - ns.y) * 0.5f), kText, name);
    if (key) {
        ImVec2 b0(p.x + padx + ns.x + 10.0f, p.y + (h - kz.y - 2.0f) * 0.5f);
        ImVec2 b1(b0.x + badge_w, b0.y + kz.y + 2.0f);
        dl->AddRect(b0, b1, kBadge, 4.0f);
        text_at(dl, UiFont::Mono, ks, ImVec2(b0.x + 5.0f, b0.y + 1.0f), kStatus, key);
    }
}

// ---- Buttons -----------------------------------------------------------------
enum class Look { Rail, Bar };

struct BtnOpts {
    Look look = Look::Bar;
    bool on = false;            // Rail: the accent tile. Bar: the tinted toggle.
    bool enabled = true;
    const char* tip = nullptr;
    const char* key = nullptr;  // tooltip badge
    const char* corner = nullptr;  // small key label in the tile's corner (rail)
    TipSide side = TipSide::Below;
    float icon_px = 20.0f;
    ImU32 icol = 0;             // the icon's colour instead of the skin's (0 = the skin's)
    float stroke = 1.75f;       // the icon's line weight, in its 24-unit grid (the set's own)
    float swirl = -1.0f;        // the Paint mode button: how far its droplet's colours have turned
};

// Square icon button. Press squashes it to 0.92 with an inset shade and it springs
// back with a little overshoot. Returns true on click.
bool icon_button(const char* id, Icon icon, float size, const BtnOpts& o) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    size *= g_k;                               // a grown dock (touch mode)
    const float ipx = o.icon_px * g_k;
    ImGui::PushID(id);
    if (!o.enabled) ImGui::BeginDisabled();
    // A dock that's only growing this tap: laid out and drawn, but deaf.
    bool clicked = ImGui::InvisibleButton("##b", ImVec2(size, size)) && g_dock_live;
    bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && g_dock_live;
    bool held    = ImGui::IsItemActive() && g_dock_live;
    ImGuiID sid  = ImGui::GetItemID();
    if (!o.enabled) ImGui::EndDisabled();
    ImGui::PopID();

    float s = spring(sid, held ? 0.92f : 1.0f, held ? 1400.0f : 520.0f);
    // Modern skin: under the pointer the tile swells a little and its icon to 1.15x.
    // A rail tool that has just become the active one holds its icon at 1.25x and
    // shoves it sideways, so it swings and settles like the corner key does on a press.
    const bool modern = !g_dos && !g_y2k;
    const bool hot = modern && hovered && o.enabled;
    const bool lead = modern && o.on && o.look == Look::Rail;
    // Stiffness 720 / 970 and the 106 shove: the 520 / 700 / 90 originals played back at
    // 0.85x the duration (stiffness x 1/0.85^2, shove x 1/0.85 to keep the swing's reach).
    float tile = spring(sid ^ 0x3C6EF372u, hot ? 1.06f : 1.0f, 720.0f);
    float icon_k = spring(sid ^ 0xA54FF53Au, lead ? 1.25f : hot ? 1.15f : 1.0f, 720.0f);
    static std::unordered_map<ImGuiID, bool> was_on;
    auto seen = was_on.find(sid);
    if (lead && seen != was_on.end() && !seen->second) spring_kick(sid ^ 0x510E527Fu, 106.0f * g_k);
    was_on[sid] = lead;
    float wiggle = spring(sid ^ 0x510E527Fu, 0.0f, 970.0f, 0.16f);
    ImVec2 c(pos.x + size * 0.5f, pos.y + size * 0.5f);
    float hs = size * 0.5f * s * tile;
    ImVec2 a(c.x - hs, c.y - hs), b(c.x + hs, c.y + hs);
    float r = (o.look == Look::Rail ? 11.0f : 10.0f) * g_k * s * tile;

    if (g_dos) {
        // Solid CGA blocks: light cyan = active tool, light magenta = toggle on,
        // blue while pressed, dark gray on hover. Icons and corner keys go black on
        // a lit block.
        ImU32 bg = 0, icol = cga::white, kcol = cga::light_gray;
        if (held && o.enabled)  bg = cga::blue;
        else if (o.on)          { bg = o.look == Look::Rail ? cga::light_cyan : cga::light_magenta;
                                  icol = kcol = cga::black; }
        else if (hovered && o.enabled) bg = cga::dark_gray;
        if (bg) dl->AddRectFilled(ImVec2(pos.x, pos.y), ImVec2(pos.x + size, pos.y + size), bg);
        if (!o.enabled) icol = cga::dark_gray;
        if (o.icol && !o.on) icol = o.icol;
        if (o.swirl >= 0.0f) draw_pixel_droplet_swirl(dl, c, g_k > 1.0f ? 4.0f : 2.0f, o.swirl, o.on);
        else                 draw_pixel_icon(dl, icon, c, g_k > 1.0f ? 4.0f : 2.0f, icol);
        if (o.corner) {
            // 8 px is the only crisp size that fits a corner (16 would cover the icon),
            // so legibility comes from weight: white, drawn twice 1 px apart.
            if (!o.on) kcol = cga::white;
            ImVec2 ks = text_size(UiFont::Mono, 8.0f, o.corner);
            ImVec2 kp(pos.x + size - 3.0f - ks.x, pos.y + size - 2.0f - ks.y);
            text_at(dl, UiFont::Mono, 8.0f, kp, kcol, o.corner);
            text_at(dl, UiFont::Mono, 8.0f, ImVec2(kp.x + 1.0f, kp.y), kcol, o.corner);
        }
        if (hovered && o.tip) tooltip(ImVec2(pos.x, pos.y), ImVec2(pos.x + size, pos.y + size),
                                      o.side, o.tip, o.key);
        return clicked && o.enabled;
    }

    ImU32 icol;
    if (o.on && o.look == Look::Rail) {
        // Raised accent tile: soft glow, top-lit gradient, highlight line.
        for (int i = 1; i <= 3; i++) {
            float e = (float)i * 2.0f;
            dl->AddRectFilled(ImVec2(a.x - e, a.y - e + 2.0f), ImVec2(b.x + e, b.y + e + 2.0f),
                              with_alpha(kAccent, 0.10f), r + e);
        }
        int v0 = dl->VtxBuffer.Size;
        dl->AddRectFilled(a, b, kAccent, r);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, a,
                                                      ImVec2(a.x, b.y), kAccentHi, kAccentLo);
        dl->AddLine(ImVec2(a.x + r, a.y + 1.0f), ImVec2(b.x - r, a.y + 1.0f),
                    IM_COL32(255, 255, 255, 89), 1.0f);
        icol = IM_COL32_WHITE;
    } else if (o.on) {
        dl->AddRectFilled(a, b, kTint, r);
        icol = kTintText;
    } else {
        if (hovered && o.enabled) dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 18), r);
        icol = o.look == Look::Rail ? kTextRail : kText;
    }
    if (held) {
        dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 46), r);
        dl->AddRectFilled(a, ImVec2(b.x, a.y + 3.0f), IM_COL32(0, 0, 0, 40), r,
                          ImDrawFlags_RoundCornersTop);
    }
    if (o.icol && !o.on) icol = o.icol;
    if (!o.enabled) icol = with_alpha(icol, 0.35f);
    if (o.swirl >= 0.0f) draw_droplet_swirl(dl, ImVec2(c.x + wiggle, c.y), ipx * s * icon_k, o.swirl, o.on);
    else                 draw_icon(dl, icon, ImVec2(c.x + wiggle, c.y), ipx * s * icon_k, icol, o.stroke);
    if (o.corner) {
        ImVec2 ks = text_size(UiFont::MonoMedium, 11.0f * g_k, o.corner);
        text_at(dl, UiFont::MonoMedium, 11.0f * g_k, ImVec2(b.x - 4.0f * g_k - ks.x, b.y - 3.0f * g_k - ks.y),
                with_alpha(icol, 0.9f), o.corner);
    }
    if (hovered && o.tip) tooltip(ImVec2(pos.x, pos.y), ImVec2(pos.x + size, pos.y + size),
                                  o.side, o.tip, o.key);
    return clicked && o.enabled;
}

// Plain-text toggle chip (paint target, skin choice): tinted when on.
// `enabled` false: greyed, no hover, never clicks (still hoverable for its tooltip).
// w = 0: as wide as its label needs.
bool chip(const char* label, bool on, float h = 30.0f, bool enabled = true, float w = 0.0f) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 ts = text_size(UiFont::Sans, 13.0f, label);
    ImVec2 size(w > 0.0f ? w : ts.x + 24.0f, h);
    ImVec2 pos = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(label, size) && enabled;
    bool hovered = ImGui::IsItemHovered() && enabled;
    bool held = ImGui::IsItemActive() && enabled;
    float s = spring(ImGui::GetItemID(), held ? 0.94f : 1.0f, held ? 1400.0f : 520.0f);
    ImVec2 c(pos.x + size.x * 0.5f, pos.y + size.y * 0.5f);
    ImVec2 a(c.x - size.x * 0.5f * s, c.y - size.y * 0.5f * s);
    ImVec2 b(c.x + size.x * 0.5f * s, c.y + size.y * 0.5f * s);
    if (g_dos) {
        if (on) dl->AddRectFilled(a, b, cga::light_cyan);
        else if (hovered) dl->AddRectFilled(a, b, cga::dark_gray);
        dl->AddRect(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), on ? cga::light_cyan : cga::light_gray,
                    0.0f, 0, 2.0f);
        text_at(dl, UiFont::Sans, 16.0f, ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f),
                on ? cga::black : enabled ? cga::white : cga::dark_gray, label);
        return clicked;
    }
    if (on) dl->AddRectFilled(a, b, kTint, 8.0f);
    else if (hovered) dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 18), 8.0f);
    dl->AddRect(a, b, on ? accent_shade(0.0f, 140) : kBorder, 8.0f);
    text_at(dl, UiFont::Sans, 13.0f * s, ImVec2(c.x - ts.x * 0.5f * s, c.y - ts.y * 0.5f * s),
            on ? kTintText : enabled ? kText : kMuted, label);
    return clicked;
}

void vdivider(float h = 22.0f, float margin = 4.0f) {
    if (g_dos) h = 28.0f;
    h *= g_k; margin *= g_k;                  // a grown dock (touch mode)
    ImGui::SameLine(0.0f, margin);
    ImVec2 p = ImGui::GetCursorScreenPos();
    float bh = kBarBtn * g_k;
    const float t = g_dos ? 2.0f : 1.0f;      // DOS rules are 2 px, like its frames
    ImGui::Dummy(ImVec2(t, bh));
    float x = std::floor(p.x) + t * 0.5f;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(x, p.y + (bh - h) * 0.5f),
                                        ImVec2(x, p.y + (bh + h) * 0.5f), kDivider, t);
    ImGui::SameLine(0.0f, margin);
}

void hdivider(float width, float margin, ImU32 col, float h) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(width, h));
    const float t = g_dos ? 2.0f : 1.0f;
    if (g_dos) margin = std::min(margin, 4.0f);
    float y = std::floor(p.y + h * 0.5f) + t * 0.5f;
    ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x + margin, y), ImVec2(p.x + width - margin, y), col, t);
}

// ---- Formatting ------------------------------------------------------------
void fmt_k(char* out, size_t n, uint32_t v) {
    if (v < 1000)            std::snprintf(out, n, "%u", v);
    else if (v < 1000000)    std::snprintf(out, n, "%.1fk", v / 1000.0);
    else                     std::snprintf(out, n, "%.2fM", v / 1000000.0);
}
void fmt_thousands(char* out, size_t n, uint32_t v) {
    char raw[16];
    std::snprintf(raw, sizeof raw, "%u", v);
    size_t len = std::strlen(raw), o = 0;
    for (size_t i = 0; i < len && o + 2 < n; i++) {
        out[o++] = raw[i];
        size_t left = len - i - 1;
        if (left > 0 && left % 3 == 0) out[o++] = ',';
    }
    out[o] = '\0';
}

// File name for the top-left panel: basename without .chisel, or "Untitled".
void project_name(char* out, size_t n, const char* path) {
    if (!path || !*path) { std::snprintf(out, n, "Untitled"); return; }
    const char* base = path;
    for (const char* p = path; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
    size_t len = std::strlen(base);
    if (len > 7 && std::strcmp(base + len - 7, ".chisel") == 0) len -= 7;
    const size_t max_chars = 28;
    if (len > max_chars) std::snprintf(out, n, "%.*s...", (int)(max_chars - 3), base);
    else                 std::snprintf(out, n, "%.*s", (int)len, base);
}

// ---- Alpha swatch ------------------------------------------------------------
// `bare`: no backing tile or inset; the stamp alone fills the square.
// `rgb`: a decal's 16x16 colours (packed, R low); each cell is that colour scaled by
// the preview's value, so the stamp's shape still reads. nullptr: the grey stamp.
void draw_alpha_preview(ImDrawList* dl, ImVec2 a, float size, const float* preview, bool bare = false,
                        const uint32_t* rgb = nullptr) {
    auto tint = [rgb](int i, float v) {
        const uint32_t c = rgb[i];
        auto ch = [&](int sh) { return (int)(((c >> sh) & 255u) * v + 0.5f); };
        return IM_COL32(ch(0), ch(8), ch(16), 255);
    };
    if (!bare) {
        dl->AddRectFilled(a, ImVec2(a.x + size, a.y + size), g_dos ? cga::black : IM_COL32(0x0E, 0x0E, 0x11, 255),
                          rad(7.0f));
        dl->AddRect(a, ImVec2(a.x + size, a.y + size), g_dos ? cga::light_gray : IM_COL32(255, 255, 255, 46),
                    rad(7.0f), 0, g_dos ? 2.0f : 1.0f);
    }
    if (!preview) return;
    float inset = bare ? 0.0f : size * 0.18f;
    if (g_dos) {
        // DOS keeps the hard 16x16 cells: pixels are the look.
        float cell = (size - inset * 2.0f) / 16.0f;
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {
                float v = preview[y * 16 + x];
                if (v <= 0.02f) continue;
                int g = (int)(v * 242.0f + 0.5f);
                dl->AddRectFilled(ImVec2(a.x + inset + x * cell, a.y + inset + y * cell),
                                  ImVec2(a.x + inset + (x + 1) * cell, a.y + inset + (y + 1) * cell),
                                  rgb ? tint(y * 16 + x, v)
                                      : IM_COL32(g, g, (int)(g * 1.02f > 255 ? 255 : g * 1.02f), 255));
            }
        return;
    }
    // Crisp cells with a narrow soft edge: each cell is flat across most of its width
    // and blends into its neighbour over a band of 40% of a cell (under a pixel at
    // these sizes) — antialiased steps rather than a blur. Built as a grid with two
    // lines per cell (flat start, flat end); a quad between two lines of one cell is
    // flat, one across a boundary is shaded from its corners, which is exactly that
    // band. Black where the stamp is empty, so the whole image shows.
    if (bare) dl->AddRectFilled(a, ImVec2(a.x + size, a.y + size), IM_COL32(0, 0, 0, 255));
    const float cell = (size - inset * 2.0f) / 16.0f, band = cell * 0.4f;
    float g[32];
    for (int i = 0; i < 16; i++) {
        g[2 * i]     = inset + i * cell + (i == 0 ? 0.0f : band * 0.5f);
        g[2 * i + 1] = inset + (i + 1) * cell - (i == 15 ? 0.0f : band * 0.5f);
    }
    auto v = [&](int jx, int jy) { return preview[(jy >> 1) * 16 + (jx >> 1)]; };
    auto col = [&](int jx, int jy) {
        if (rgb) return tint((jy >> 1) * 16 + (jx >> 1), std::max(0.0f, std::min(1.0f, v(jx, jy))));
        int c = (int)(std::max(0.0f, std::min(1.0f, v(jx, jy))) * 242.0f + 0.5f);
        return IM_COL32(c, c, std::min(255, (int)(c * 1.02f)), 255);
    };
    for (int jy = 0; jy < 31; jy++)
        for (int jx = 0; jx < 31; jx++) {
            if (v(jx, jy) <= 0.02f && v(jx + 1, jy) <= 0.02f &&
                v(jx, jy + 1) <= 0.02f && v(jx + 1, jy + 1) <= 0.02f) continue;
            dl->AddRectFilledMultiColor(ImVec2(a.x + g[jx], a.y + g[jy]), ImVec2(a.x + g[jx + 1], a.y + g[jy + 1]),
                                        col(jx, jy), col(jx + 1, jy), col(jx + 1, jy + 1), col(jx, jy + 1));
        }
}

// ---- Popups ------------------------------------------------------------------
// Popups get the panel material and pop in on the same spring as the buttons.
// Returns true if open (caller must end_skin_popup). `slide` drifts the window
// into place: only for popups whose position is set with ImGuiCond_Always every
// frame, or the offset would accumulate.
bool begin_skin_popup(const char* id, ImVec2 pad, bool slide = true) {
    ImGuiID sid = ImGui::GetID(id);
    bool open = ImGui::IsPopupOpen(id);
    if (!open) spring_reset(sid, 0.0f);
    float t = open ? spring(sid, 1.0f, 300.0f, 0.55f) : 0.0f;
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, pad);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, std::max(0.0f, std::min(1.0f, t * 1.4f)));
    // Popups open from inside the tight-packed panels; give them the normal rhythm back.
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 7.0f));
    bool vis = ImGui::BeginPopup(id);
    if (vis) {
        // The pop: drift down into place. Shift the whole window, not just its
        // background, so content and panel move together.
        float dy = (1.0f - t) * -8.0f;
        if (slide && std::fabs(dy) > 0.05f) {
            ImGuiWindow* w = ImGui::GetCurrentWindow();
            ImGui::SetWindowPos(ImVec2(w->Pos.x, w->Pos.y + dy), ImGuiCond_Always);
        }
        ui_skin_popup_background();
    } else {
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
    }
    return vis;
}
void end_skin_popup() {
    ImGui::EndPopup();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
}

// ---- Style -------------------------------------------------------------------
// The ImGui colours that carry the accent: rerun alone when only the accent changes.
void apply_accent_style() {
    ImVec4* c = ImGui::GetStyle().Colors;
    auto v = [](ImU32 u, float a) { ImVec4 f = ImGui::ColorConvertU32ToFloat4(u); f.w = a; return f; };
    c[ImGuiCol_CheckMark]           = v(accent_shade(0.82f), 1.0f);
    c[ImGuiCol_SliderGrab]          = v(accent_shade(0.15f), 1.0f);
    c[ImGuiCol_SliderGrabActive]    = v(accent_shade(0.35f), 1.0f);
    c[ImGuiCol_ButtonActive]        = v(accent_shade(0.0f), 0.55f);
    c[ImGuiCol_Header]              = v(accent_shade(0.0f), 0.30f);
    c[ImGuiCol_HeaderActive]        = v(accent_shade(0.0f), 0.45f);
    c[ImGuiCol_TabSelected]         = v(accent_shade(0.0f), 0.40f);
    c[ImGuiCol_TabSelectedOverline] = v(accent_shade(0.15f), 1.0f);
}

void apply_modern_style() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 12.0f; s.PopupRounding = 12.0f; s.ChildRounding = 8.0f;
    s.FrameRounding = 6.0f; s.GrabRounding = 6.0f; s.TabRounding = 6.0f;
    s.ScrollbarRounding = 6.0f;
    s.FramePadding = ImVec2(8.0f, 5.0f);
    s.ItemSpacing = ImVec2(8.0f, 8.0f);
    s.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
    s.GrabMinSize = 12.0f;
    s.PopupBorderSize = 1.0f;
    s.WindowBorderSize = 1.0f;
    s.FrameBorderSize = 0.0f;
    s.TabBorderSize = 0.0f;
    ImVec4* c = s.Colors;
    auto rgba = [](int r, int g, int b, float a) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); };
    c[ImGuiCol_Text]              = rgba(0xEC, 0xEA, 0xF2, 1.0f);
    c[ImGuiCol_TextDisabled]      = rgba(0xA9, 0xA6, 0xB6, 1.0f);
    c[ImGuiCol_WindowBg]          = rgba(18, 18, 22, 0.97f);
    c[ImGuiCol_PopupBg]           = rgba(14, 14, 17, 0.97f);
    c[ImGuiCol_Border]            = rgba(255, 255, 255, 0.10f);
    c[ImGuiCol_FrameBg]           = rgba(255, 255, 255, 0.09f);
    c[ImGuiCol_FrameBgHovered]    = rgba(255, 255, 255, 0.13f);
    c[ImGuiCol_FrameBgActive]     = rgba(255, 255, 255, 0.17f);
    c[ImGuiCol_TitleBg]           = rgba(18, 18, 22, 1.0f);
    c[ImGuiCol_TitleBgActive]     = rgba(30, 28, 38, 1.0f);
    apply_accent_style();
    c[ImGuiCol_Button]            = rgba(255, 255, 255, 0.06f);
    c[ImGuiCol_ButtonHovered]     = rgba(255, 255, 255, 0.11f);
    c[ImGuiCol_HeaderHovered]     = rgba(255, 255, 255, 0.08f);
    c[ImGuiCol_Separator]         = rgba(255, 255, 255, 0.12f);
    c[ImGuiCol_Tab]               = rgba(255, 255, 255, 0.04f);
    c[ImGuiCol_TabHovered]        = rgba(255, 255, 255, 0.10f);
    c[ImGuiCol_ScrollbarBg]       = rgba(0, 0, 0, 0.0f);
    c[ImGuiCol_ScrollbarGrab]     = rgba(255, 255, 255, 0.14f);
    c[ImGuiCol_ModalWindowDimBg]  = rgba(8, 8, 10, 0.55f);
}

// ImGui widgets in Y2K: brushed-gray windows, inset dark fields, orange marks and
// grabs, small radii.
void apply_y2k_style() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 4.0f; s.PopupRounding = 4.0f; s.ChildRounding = 3.0f;
    s.FrameRounding = 3.0f; s.GrabRounding = 3.0f; s.TabRounding = 3.0f; s.ScrollbarRounding = 3.0f;
    s.FramePadding = ImVec2(6.0f, 3.0f);
    s.ItemSpacing = ImVec2(6.0f, 5.0f);
    s.ItemInnerSpacing = ImVec2(6.0f, 4.0f);
    s.GrabMinSize = 12.0f;
    s.PopupBorderSize = s.WindowBorderSize = 1.0f;
    s.FrameBorderSize = 1.0f;
    s.TabBorderSize = 0.0f;
    ImVec4* c = s.Colors;
    auto hex = [](unsigned v, float a = 1.0f) {
        return ImVec4(((v >> 16) & 0xFF) / 255.0f, ((v >> 8) & 0xFF) / 255.0f, (v & 0xFF) / 255.0f, a);
    };
    c[ImGuiCol_Text]              = hex(0xE6E6E6);
    c[ImGuiCol_TextDisabled]      = hex(0x9C9CA2);
    c[ImGuiCol_WindowBg]          = hex(0x3B3B3F);
    c[ImGuiCol_PopupBg]           = hex(0x3B3B3F, 0.98f);
    c[ImGuiCol_Border]            = hex(0x141416);
    c[ImGuiCol_BorderShadow]      = hex(0xFFFFFF, 0.06f);
    c[ImGuiCol_FrameBg]           = hex(0x1D1D20);
    c[ImGuiCol_FrameBgHovered]    = hex(0x26262A);
    c[ImGuiCol_FrameBgActive]     = hex(0x2C2C31);
    c[ImGuiCol_TitleBg]           = hex(0x2F2F33);
    c[ImGuiCol_TitleBgActive]     = hex(0x3F3F43);
    c[ImGuiCol_CheckMark]         = hex(0xF28C28);
    c[ImGuiCol_SliderGrab]        = hex(0xF28C28);
    c[ImGuiCol_SliderGrabActive]  = hex(0xFFC266);
    c[ImGuiCol_Button]            = hex(0x55555A);
    c[ImGuiCol_ButtonHovered]     = hex(0x6C6C71);
    c[ImGuiCol_ButtonActive]      = hex(0xF28C28);
    c[ImGuiCol_Header]            = hex(0xF28C28, 0.55f);
    c[ImGuiCol_HeaderHovered]     = hex(0x6C6C71);
    c[ImGuiCol_HeaderActive]      = hex(0xF28C28, 0.75f);
    c[ImGuiCol_Separator]         = hex(0x141416);
    c[ImGuiCol_Tab]               = hex(0x2F2F33);
    c[ImGuiCol_TabHovered]        = hex(0x6C6C71);
    c[ImGuiCol_TabSelected]       = hex(0x55555A);
    c[ImGuiCol_TabSelectedOverline] = hex(0xF28C28);
    c[ImGuiCol_ScrollbarBg]       = hex(0x1D1D20);
    c[ImGuiCol_ScrollbarGrab]     = hex(0x6C6C71);
    c[ImGuiCol_TextSelectedBg]    = hex(0xF28C28, 0.45f);
    c[ImGuiCol_ModalWindowDimBg]  = hex(0x000000, 0.45f);
}

// ImGui widgets (menu, dialogs, file browser) in CGA: square everything, black
// fields on blue frames, light cyan for marks and grabs, yellow for headings.
void apply_dos_style() {
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = s.PopupRounding = s.ChildRounding = 0.0f;
    s.FrameRounding = s.GrabRounding = s.TabRounding = s.ScrollbarRounding = 0.0f;
    s.FramePadding = ImVec2(8.0f, 4.0f);
    s.ItemSpacing = ImVec2(8.0f, 8.0f);
    s.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
    s.GrabMinSize = 16.0f;
    s.PopupBorderSize = s.WindowBorderSize = 2.0f;
    s.FrameBorderSize = 0.0f;
    s.TabBorderSize = 0.0f;
    s.AntiAliasedLines = false;          // 2 px rules stay hard-edged
    s.AntiAliasedFill = false;
    ImVec4* c = s.Colors;
    auto hex = [](unsigned v, float a = 1.0f) {
        return ImVec4(((v >> 16) & 0xFF) / 255.0f, ((v >> 8) & 0xFF) / 255.0f, (v & 0xFF) / 255.0f, a);
    };
    for (int i = 0; i < ImGuiCol_COUNT; i++) c[i] = hex(0x000000);
    c[ImGuiCol_Text]              = hex(0xFFFFFF);
    c[ImGuiCol_TextDisabled]      = hex(0xAAAAAA);
    c[ImGuiCol_WindowBg]          = hex(0x000000);
    c[ImGuiCol_ChildBg]           = hex(0x000000, 0.0f);
    c[ImGuiCol_PopupBg]           = hex(0x0000AA);
    c[ImGuiCol_Border]            = hex(0xAAAAAA);
    c[ImGuiCol_BorderShadow]      = hex(0x000000, 0.0f);
    c[ImGuiCol_FrameBg]           = hex(0x0000AA);
    c[ImGuiCol_FrameBgHovered]    = hex(0x5555FF);
    c[ImGuiCol_FrameBgActive]     = hex(0x5555FF);
    c[ImGuiCol_TitleBg]           = hex(0x0000AA);
    c[ImGuiCol_TitleBgActive]     = hex(0x0000AA);
    c[ImGuiCol_TitleBgCollapsed]  = hex(0x0000AA);
    c[ImGuiCol_MenuBarBg]         = hex(0xAAAAAA);
    c[ImGuiCol_ScrollbarBg]       = hex(0x000000);
    c[ImGuiCol_ScrollbarGrab]     = hex(0x55FFFF);
    c[ImGuiCol_ScrollbarGrabHovered] = hex(0xFFFFFF);
    c[ImGuiCol_ScrollbarGrabActive]  = hex(0xFFFF55);
    c[ImGuiCol_CheckMark]         = hex(0x55FFFF);
    c[ImGuiCol_SliderGrab]        = hex(0x55FFFF);
    c[ImGuiCol_SliderGrabActive]  = hex(0xFFFF55);
    c[ImGuiCol_Button]            = hex(0x0000AA);
    c[ImGuiCol_ButtonHovered]     = hex(0x5555FF);
    c[ImGuiCol_ButtonActive]      = hex(0x00AAAA);
    c[ImGuiCol_Header]            = hex(0x00AAAA);
    c[ImGuiCol_HeaderHovered]     = hex(0x555555);
    c[ImGuiCol_HeaderActive]      = hex(0x00AAAA);
    c[ImGuiCol_Separator]         = hex(0x555555);
    c[ImGuiCol_SeparatorHovered]  = hex(0xAAAAAA);
    c[ImGuiCol_SeparatorActive]   = hex(0xFFFFFF);
    c[ImGuiCol_ResizeGrip]        = hex(0x555555);
    c[ImGuiCol_ResizeGripHovered] = hex(0xAAAAAA);
    c[ImGuiCol_ResizeGripActive]  = hex(0xFFFFFF);
    c[ImGuiCol_InputTextCursor]   = hex(0xFFFF55);
    c[ImGuiCol_Tab]               = hex(0x000000);
    c[ImGuiCol_TabHovered]        = hex(0x555555);
    c[ImGuiCol_TabSelected]       = hex(0x0000AA);
    c[ImGuiCol_TabSelectedOverline] = hex(0x55FFFF);
    c[ImGuiCol_TabDimmed]         = hex(0x000000);
    c[ImGuiCol_TabDimmedSelected] = hex(0x0000AA);
    c[ImGuiCol_PlotLines]         = hex(0x55FF55);
    c[ImGuiCol_PlotHistogram]     = hex(0x55FF55);
    c[ImGuiCol_TableHeaderBg]     = hex(0x0000AA);
    c[ImGuiCol_TableBorderStrong] = hex(0xAAAAAA);
    c[ImGuiCol_TableBorderLight]  = hex(0x555555);
    c[ImGuiCol_TextSelectedBg]    = hex(0x00AAAA);
    c[ImGuiCol_TextLink]          = hex(0x55FFFF);
    c[ImGuiCol_DragDropTarget]    = hex(0xFFFF55);
    c[ImGuiCol_NavCursor]         = hex(0xFFFF55);
    c[ImGuiCol_NavWindowingHighlight] = hex(0xFFFFFF);
    c[ImGuiCol_NavWindowingDimBg] = hex(0x000000, 0.5f);
    c[ImGuiCol_ModalWindowDimBg]  = hex(0x000000, 0.5f);
}

// ---- Panels ------------------------------------------------------------------
// The alpha (stamp) picker: built-ins + loaded images, then "+" to load one.
// Opens beside whatever button armed "##alphapick" (the modern rail, the Y2K shelf).
// `strip`: one row that grows sideways out of the rail edge (`at` = its left edge,
// vertically centred); otherwise a titled 5-wide grid with its top-left at `at`.
// Returns true while the strip is open or still retracting.
// The swatch picker, shared by the brush alphas and the bucket's fill patterns: `lib`
// is what it lists, `active` the slot a pick writes, `id` the popup the caller opens.
// `loadable` adds the "+" tile that asks for an image (alphas only, for now).
// What a swatch strip or grid shows: n tiles, each drawn by draw(), and an optional
// "+" tile at the end that sets *plus.
struct SwatchSet {
    int n = 0;
    std::function<void(ImDrawList*, ImVec2 at, float size, int i, bool bare)> draw;
    std::function<const char*(int)> name;
    bool* plus = nullptr;
    const char* plus_tip = nullptr;
};

void plus_tile(ImDrawList* pdl, ImVec2 p) {
    pdl->AddRect(ImVec2(p.x + 7, p.y + 7), ImVec2(p.x + 37, p.y + 37),
                 g_dos ? cga::light_gray : IM_COL32(255, 255, 255, 60), rad(7.0f), 0, g_dos ? 2.0f : 1.0f);
    pdl->AddLine(ImVec2(p.x + 16, p.y + 22), ImVec2(p.x + 28, p.y + 22), kText, 1.75f);
    pdl->AddLine(ImVec2(p.x + 22, p.y + 16), ImVec2(p.x + 22, p.y + 28), kText, 1.75f);
}

bool swatch_picker_popup(const SwatchSet& set, int& active, const char* id, const char* title,
                         ImVec2 at, bool strip = false, bool* picked = nullptr) {
    const int per_row = strip ? 10 : 5;
    const bool loadable = set.plus != nullptr;
    auto swatches = [&]() {
        int n = set.n;
        for (int i = 0; i < n; i++) {
            if (i % per_row) ImGui::SameLine();
            ImVec2 p = ImGui::GetCursorScreenPos();
            char id[24]; std::snprintf(id, sizeof id, "##al%d", i);
            if (ImGui::InvisibleButton(id, ImVec2(44, 44))) {
                active = i;
                if (picked) *picked = true;
                ImGui::CloseCurrentPopup();
            }
            bool hv = ImGui::IsItemHovered();
            ImDrawList* pdl = ImGui::GetWindowDrawList();
            // Strip: the bare stamp nearly fills the slot, so the selection / hover
            // fill shows only as a 3 px ring (rounding cut to clear the image corners).
            const float rr = strip ? rad(6.0f) : rad(10.0f);
            if (active == i)
                pdl->AddRectFilled(p, ImVec2(p.x + 44, p.y + 44), kAccent, rr);
            else if (hv)
                pdl->AddRectFilled(p, ImVec2(p.x + 44, p.y + 44),
                                   g_dos ? cga::dark_gray : IM_COL32(255, 255, 255, 18), rr);
            if (strip) set.draw(pdl, ImVec2(p.x + 3, p.y + 3), 38.0f, i, true);
            else       set.draw(pdl, ImVec2(p.x + 7, p.y + 7), 30.0f, i, false);
            if (hv) tooltip(p, ImVec2(p.x + 44, p.y + 44), TipSide::Below, set.name(i), nullptr);
        }
        if (!loadable) return;
        if (n % per_row) ImGui::SameLine();
        ImVec2 p = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##alLoad", ImVec2(44, 44))) {
            *set.plus = true;
            ImGui::CloseCurrentPopup();
        }
        bool hv = ImGui::IsItemHovered();
        ImDrawList* pdl = ImGui::GetWindowDrawList();
        if (hv) pdl->AddRectFilled(p, ImVec2(p.x + 44, p.y + 44),
                                   g_dos ? cga::dark_gray : IM_COL32(255, 255, 255, 18), rad(10.0f));
        plus_tile(pdl, p);
        if (hv) tooltip(p, ImVec2(p.x + 44, p.y + 44), TipSide::Below, set.plus_tip, nullptr);
    };

    if (!strip) {
        ImGui::SetNextWindowPos(at, ImGuiCond_Always);
        if (begin_skin_popup(id, ImVec2(12, 12))) {
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6, 6));
            text_at(ImGui::GetWindowDrawList(), UiFont::SansSemibold, 11.0f,
                    ImGui::GetCursorScreenPos(), g_dos ? cga::yellow : kMuted, title);
            ImGui::Dummy(ImVec2(0, g_dos ? 18.0f : 14.0f));
            swatches();
            ImGui::PopStyleVar();
            end_skin_popup();
        }
        return false;
    }

    // The strip: its frame is drawn only as wide as the reveal spring says, starting
    // from one swatch, and the swatches are clipped to it, so the row slides out of
    // the rail edge. Critically damped, so the frame never overshoots its contents.
    // ImGui closes a popup on the spot, so the way back is drawn here: the last
    // frame's geometry, retracting to one swatch on the foreground list, with no
    // hit-testing — the pick has already happened.
    // The last open frame's geometry, per popup (the alpha, pattern and shape strips
    // each retract from their own).
    static ImVec2 geo_wp[3], geo_ws[3];
    const int gi = std::strcmp(id, "##alphapick") == 0 ? 0 : std::strcmp(id, "##patternpick") == 0 ? 1 : 2;
    ImVec2& last_wp = geo_wp[gi];
    ImVec2& last_ws = geo_ws[gi];
    const bool open = ImGui::IsPopupOpen(id);
    float t = spring(ImGui::GetID(id), open ? 1.0f : 0.0f, 800.0f, 1.0f);
    t = std::max(0.0f, std::min(1.0f, t));
    const float w0 = 44.0f + 10.0f;   // one swatch + padding: what it grows out of
    if (!open) {
        if (t < 0.03f || last_ws.x <= w0) return false;
        float rw = w0 + (last_ws.x - w0) * t;
        ImVec2 b(last_wp.x + rw, last_wp.y + last_ws.y);
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        panel_bg(fg, last_wp, b, 14.0f);
        fg->PushClipRect(last_wp, b, true);
        const int n = set.n;
        for (int i = 0; i <= n; i++) {
            if (i == n && !loadable) break;
            ImVec2 p(last_wp.x + 5.0f + (i % per_row) * 48.0f, last_wp.y + 5.0f + (i / per_row) * 48.0f);
            if (i == n) { plus_tile(fg, p); break; }
            if (active == i)
                fg->AddRectFilled(p, ImVec2(p.x + 44, p.y + 44), kAccent, rad(6.0f));
            set.draw(fg, ImVec2(p.x + 3, p.y + 3), 38.0f, i, true);
        }
        fg->PopClipRect();
        return true;
    }
    ImGui::SetNextWindowPos(at, ImGuiCond_Always, ImVec2(0.0f, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(5, 5));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 4));
    if (ImGui::BeginPopup(id)) {
        ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        last_wp = wp; last_ws = ws;
        float rw = ws.x > w0 ? w0 + (ws.x - w0) * t : ws.x;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PushClipRectFullScreen();
        panel_bg(dl, wp, ImVec2(wp.x + rw, wp.y + ws.y), 14.0f);
        dl->PopClipRect();
        ImGui::PushClipRect(wp, ImVec2(wp.x + rw, wp.y + ws.y), true);
        swatches();
        ImGui::PopClipRect();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    return true;
}

SwatchSet alpha_set(const AlphaLibrary* lib, bool* plus, const char* plus_tip) {
    SwatchSet s;
    s.n = lib->count();
    s.draw = [lib](ImDrawList* dl, ImVec2 at, float size, int i, bool bare) {
        const AlphaEntry& e = lib->get(i);
        draw_alpha_preview(dl, at, size, e.preview, bare, e.is_decal() ? e.preview_rgb : nullptr);
    };
    s.name = [lib](int i) { return lib->get(i).name.c_str(); };
    s.plus = plus;
    s.plus_tip = plus_tip;
    return s;
}

// Object mode's Insert parts (kit_library.h). Their names on the classic dock's five tiles:
const Icon kShapeIcon[InputState::kInsertShapes] = {Icon::ShapeSphere, Icon::ModeInsert, Icon::ShapeCylinder,
                                                    Icon::ShapeTorus, Icon::ShapePyramid};
const char* const kShapeName[InputState::kInsertShapes] = {"Sphere", "Box", "Cylinder", "Torus", "Pyramid"};
// A part's tile looks like an alpha stamp: a black square, its picture on it. Cutters are red, as on the model.
void draw_part_tile(ImDrawList* dl, ImVec2 at, float size, const KitPart& p) {
    dl->AddRectFilled(at, ImVec2(at.x + size, at.y + size), IM_COL32(0, 0, 0, 255));
    constexpr int N = KitPart::kIcon;
    if ((int)p.icon.size() != N * N) return;
    const float c = size / N;
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; ) {
            const int v = p.icon[y * N + x];
            int e = x + 1;
            while (e < N && std::abs(p.icon[y * N + e] - v) < (v ? 6 : 1)) e++;   // a run of near enough one grey
            if (v) dl->AddRectFilled(ImVec2(at.x + x * c, at.y + y * c), ImVec2(at.x + e * c + 0.5f, at.y + (y + 1) * c + 0.5f),
                                     p.cut ? IM_COL32(v, v * 2 / 5, v * 2 / 5, 255) : IM_COL32(v, v, std::min(255, v + 4), 255));
            x = e;
        }
}

// Paint mode's tools are all the paint brush underneath (its colour, size and layer);
// the tool says what a click does with it.
enum class RailTool { Brush, Bucket, Picker, Stipple, Blend };
bool alpha_picker_popup(InputState& input, const AlphaLibrary* alpha_lib, ImVec2 at, bool strip = false) {
    return swatch_picker_popup(alpha_set(alpha_lib, &input.load_alpha_dialog_active, "Load an image: grey makes an alpha, colour a decal"),
                               input.active_alpha, "##alphapick", "BRUSH ALPHA", at, strip);
}
bool pattern_picker_popup(InputState& input, ImVec2 at, bool strip = false) {
    return swatch_picker_popup(alpha_set(&fill_patterns(), nullptr, nullptr),
                               input.fill_pattern, "##patternpick", "FILL PATTERN", at, strip);
}
void label_item(UiFont f, float px, ImU32 col, const char* s, float min_w, float h);
// The kits, a row of tiles each. A pick arms Insert with that part; the "+" opens a mesh to add to the scene instead.
bool part_picker_popup(InputState& input, ImVec2 at) {
    ImGui::SetNextWindowPos(at, ImGuiCond_Always);
    if (!begin_skin_popup("##shapepick", ImVec2(12, 10))) return false;
    KitLibrary& lib = kit_library();
    lib.refresh(input.sphere_kind == InputState::SphereKind::UV);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 4));
    const float tile = 44.0f;
    const int per_row = 9;
    for (size_t ki = 0; ki < lib.kits.size(); ki++) {
        const Kit& k = lib.kits[ki];
        label_item(UiFont::SansSemibold, 11.0f, kMuted, k.name.c_str(), 0.0f, 16.0f);
        for (int i = 0; i < k.count + (ki == 0 ? 1 : 0); i++) {
            if (i % per_row) ImGui::SameLine();
            const ImVec2 p = ImGui::GetCursorScreenPos(), q(p.x + tile, p.y + tile);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const int id = k.first + i;
            const bool plus = i == k.count;
            ImGui::PushID(plus ? -1 : id);
            const bool hit = ImGui::InvisibleButton("##part", ImVec2(tile, tile)), hv = ImGui::IsItemHovered();
            ImGui::PopID();
            if (!plus && input.insert_part == id) dl->AddRectFilled(p, q, kAccent, rad(8.0f));
            else if (hv) dl->AddRectFilled(p, q, g_dos ? cga::dark_gray : IM_COL32(255, 255, 255, 18), rad(8.0f));
            if (plus) plus_tile(dl, p);
            else      draw_part_tile(dl, ImVec2(p.x + 4, p.y + 4), tile - 8.0f, lib.parts[id]);
            if (hv) tooltip(p, q, TipSide::Below, plus ? "Add a mesh from a file (OBJ, PLY, STL, GLB)" : lib.parts[id].name.c_str(), nullptr);
            if (!hit) continue;
            if (plus) input.import_force_append = true;
            else { input.insert_part = id; input.interaction_mode = InputState::InteractionMode::INSERT; }
            ImGui::CloseCurrentPopup();
        }
    }
    label_item(UiFont::Sans, 11.0f, kMuted, lib.kits.size() > 4 || !settings_storage_available()
               ? "Q / E: next part" : "Your own: right-click a mesh, Add to kit", 0.0f, 16.0f);
    ImGui::PopStyleVar();
    end_skin_popup();
    return false;
}

struct RailBrush {
    const char* id; const char* name; KeyAction key; Icon icon; BrushType type;
    RailTool tool = RailTool::Brush;
};
const RailBrush kRailBrushes[] = {
    {"bDraw",    "Draw",    KeyAction::BRUSH_DRAW,    Icon::BrushDraw,    BrushType::DRAW},
    {"bClay",    "Clay",    KeyAction::BRUSH_CLAY,    Icon::BrushClay,    BrushType::CLAY},
    {"bInflate", "Inflate", KeyAction::BRUSH_INFLATE, Icon::BrushInflate, BrushType::INFLATE},
    {"bCrease",  "Crease",  KeyAction::BRUSH_CREASE,  Icon::BrushCrease,  BrushType::CREASE},
    {"bPinch",   "Pinch",   KeyAction::BRUSH_PINCH,   Icon::BrushPinch,   BrushType::PINCH},
    {"bMove",    "Move",    KeyAction::BRUSH_MOVE,    Icon::BrushMove,    BrushType::MOVE},
    {"bPose",    "Pose",    KeyAction::BRUSH_POSE,    Icon::BrushPose,    BrushType::POSE},
    {"bStipple", "Stipple", KeyAction::BRUSH_STIPPLE, Icon::BrushStipple, BrushType::STIPPLE},
    {"bClip",    "Clip",    KeyAction::BRUSH_CLIP,    Icon::BrushClip,    BrushType::CLIP},
    {"bSmooth",  "Smooth",  KeyAction::COUNT,         Icon::BrushSmooth,  BrushType::SMOOTH},
    {"bMask",    "Mask",    KeyAction::BRUSH_MASK,    Icon::BrushMask,    BrushType::MASK},
    {"bLimb",    "Limb",    KeyAction::BRUSH_LIMB,    Icon::BrushLimb,    BrushType::LIMB},
};
constexpr int kRailBrushCount = (int)(sizeof kRailBrushes / sizeof kRailBrushes[0]);

// Paint mode's own dock. Mask is here because masking is how you fence off what the
// bucket fills; Smooth smooths whichever of the two is underneath, as in sculpt.
const RailBrush kPaintBrushes[] = {
    {"pPaint",  "Paint",         KeyAction::PAINT_BRUSH,  Icon::ModePaint,   BrushType::PAINT},
    {"pStipple","Stipple",       KeyAction::PAINT_STIPPLE, Icon::BrushStipple, BrushType::PAINT, RailTool::Stipple},
    {"pBlend",  "Blend",         KeyAction::PAINT_BLEND,  Icon::PaintBlend,  BrushType::PAINT, RailTool::Blend},
    {"pBucket", "Fill Bucket",   KeyAction::PAINT_BUCKET, Icon::PaintBucket, BrushType::PAINT, RailTool::Bucket},
    {"pPicker", "Colour Picker", KeyAction::PAINT_PICKER, Icon::PaintPicker, BrushType::PAINT, RailTool::Picker},
    {"pSmooth", "Smooth",        KeyAction::COUNT,        Icon::BrushSmooth, BrushType::SMOOTH},
    {"pMask",   "Mask",          KeyAction::BRUSH_MASK,   Icon::BrushMask,   BrushType::MASK},
};
constexpr int kPaintBrushCount = (int)(sizeof kPaintBrushes / sizeof kPaintBrushes[0]);

// The brush list the rail shows: paint mode swaps in its own dock.
const RailBrush* rail_brushes(const InputState& in, int* n) {
    if (in.paint_mode) { *n = kPaintBrushCount; return kPaintBrushes; }
    *n = kRailBrushCount;
    return kRailBrushes;
}

// Is this entry the tool in hand? (The caller adds "and in EDIT mode".)
bool rail_brush_on(const InputState& in, const RailBrush& b, bool smooth_on) {
    if (b.type == BrushType::SMOOTH) return smooth_on;
    if (smooth_on || in.current_brush != b.type) return false;
    if (b.type != BrushType::PAINT) return true;
    switch (b.tool) {
        case RailTool::Bucket: return in.bucket_active;
        case RailTool::Picker: return in.color_pick_active;
        case RailTool::Stipple: return in.paint_stipple_active;
        case RailTool::Blend:   return in.paint_blend_active;
        default:               return !in.bucket_active && !in.color_pick_active
                                      && !in.paint_stipple_active && !in.paint_blend_active;
    }
}

// Take up a non-Smooth entry, the same from the rail, the touch strip and the Y2K shelf.
// The picker toggles, like its key.
void rail_pick(InputState& in, const RailBrush& b) {
    in.clear_smooth_lock();
    in.switch_brush(b.type);
    in.subtract_locked = false;
    in.interaction_mode = InputState::InteractionMode::EDIT;
    if (b.type != BrushType::PAINT) return;
    if (b.tool == RailTool::Bucket || b.tool == RailTool::Picker)
        in.paint_target_density = false;   // colour-only tools (Stipple paints density too)
    in.bucket_active = b.tool == RailTool::Bucket;
    in.paint_stipple_active = b.tool == RailTool::Stipple;
    in.paint_blend_active = b.tool == RailTool::Blend;
    in.color_pick_active = b.tool == RailTool::Picker && !in.color_pick_active;
}

constexpr float kTouchBtn  = 64.0f;   // the collapsed brush button, touch mode
constexpr float kStripRow  = 58.0f;   // one brush in the drop-down strip
constexpr float kStripW    = 184.0f;
constexpr float kStripPad  = 6.0f;

// Touch mode's brush rail: nine 46 px buttons don't fit a landscape phone (the rail
// ran off the bottom), so it collapses to one big button showing the current brush.
// Press it and drag down: a strip of every brush drops out below it, the one under
// the finger lights, and lifting there picks it — one motion. Press without dragging
// and the strip stays open instead: drag it to scroll, tap a brush to pick, tap
// anywhere else to close. Hit-testing is by hand rather than per-item ImGui buttons:
// in the press-drag case the finger went down on the big button, and opening the
// popup takes ImGui's active item away from it mid-gesture.
// Returns true while the strip is open.
bool touch_brush_picker(InputState& input, BtnOpts o, bool smooth_on, bool editing) {
    enum { CLOSED, PRESS_DRAG, BROWSE };
    static int state = CLOSED;
    static float scroll = 0.0f, travel = 0.0f, last_y = 0.0f;
    static ImVec2 press;
    static bool tracking = false;
    ImGuiIO& io = ImGui::GetIO();

    int count = 0;
    const RailBrush* list = rail_brushes(input, &count);
    int cur = -1;
    for (int i = 0; i < count && cur < 0; i++)
        if (rail_brush_on(input, list[i], smooth_on)) cur = i;

    const ImVec2 bpos = ImGui::GetCursorScreenPos();
    o.on = editing && cur >= 0; o.tip = nullptr; o.key = nullptr; o.corner = nullptr;
    o.icon_px = 30.0f;
    icon_button("tBrush", cur >= 0 ? list[cur].icon : list[0].icon, kTouchBtn, o);
    if (ImGui::IsItemActivated() && g_dock_live) {
        if (state == BROWSE) {
            std::printf("[strip] button again -> close\n");
            state = CLOSED;           // tapping the button again closes the strip
        } else {
            std::printf("[strip] open (press at %.0f,%.0f)\n", io.MousePos.x, io.MousePos.y);
            state = PRESS_DRAG;
            press = io.MousePos;
            travel = 0.0f;
            tracking = false;
            ImGui::OpenPopup("##tStrip");
        }
    }
    if (state != CLOSED && !ImGui::IsPopupOpen("##tStrip")) {   // closed from outside
        std::printf("[strip] closed by imgui (state %d)\n", state);
        state = CLOSED;
    }

    auto pick = [&](int i) {
        const RailBrush& b = list[i];
        if (b.type == BrushType::SMOOTH) {
            if (!input.smooth_locked) {
                input.smooth_locked = true;
                input.sync_live_settings();
            }
            input.interaction_mode = InputState::InteractionMode::EDIT;
        } else {
            rail_pick(input, b);
        }
    };

    const float top = bpos.y + kTouchBtn * g_k + 14.0f;
    const float content_h = count * kStripRow;
    const float h = std::max(kStripRow + 2.0f * kStripPad,
                             std::min(content_h + 2.0f * kStripPad, io.DisplaySize.y - kEdge - top));
    ImGui::SetNextWindowPos(ImVec2(kEdge, top), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(kStripW, h), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(0, 0, 0, 0));
    if (ImGui::BeginPopup("##tStrip", ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                                      ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 a = ImGui::GetWindowPos();
        const ImVec2 b(a.x + kStripW, a.y + h);
        const float view_top = a.y + kStripPad, view_bot = b.y - kStripPad;
        const float max_scroll = std::max(0.0f, content_h - (view_bot - view_top));
        const ImVec2 m = io.MousePos;
        const bool inside = m.x >= a.x && m.x < b.x && m.y >= view_top && m.y < view_bot;
        auto row_at = [&](float y) {
            int i = (int)std::floor((y - view_top + scroll) / kStripRow);
            return (i >= 0 && i < count) ? i : -1;
        };
        int lit = -1;
        if (state == PRESS_DRAG) {
            travel = std::max(travel, std::hypot(m.x - press.x, m.y - press.y));
            // Holding near either end of the strip scrolls it, faster the deeper in.
            const float zone = kStripRow * 0.8f;
            if (inside && m.y > view_bot - zone)
                scroll += 900.0f * io.DeltaTime * (m.y - (view_bot - zone)) / zone;
            else if (inside && m.y < view_top + zone && m.y > view_top)
                scroll -= 900.0f * io.DeltaTime * ((view_top + zone) - m.y) / zone;
            // Clamp BEFORE reading the row: the edge scroll overshoots the end, and a
            // row read at the overshot scroll is not the row drawn under the finger.
            scroll = std::max(0.0f, std::min(max_scroll, scroll));
            if (inside) lit = row_at(m.y);
            if (!io.MouseDown[0]) {
                if (travel > 12.0f) {
                    std::printf("[strip] drag-release travel=%.0f row=%d\n", travel, lit);
                    if (lit >= 0) pick(lit);
                    state = CLOSED;
                } else {
                    std::printf("[strip] tap -> browse travel=%.0f\n", travel);
                    state = BROWSE;   // it was a tap: leave the strip open for browsing
                }
            }
        } else if (state == BROWSE) {
            if (io.MouseClicked[0] && inside) { tracking = true; last_y = m.y; travel = 0.0f; }
            if (tracking && io.MouseDown[0]) {
                scroll -= m.y - last_y;
                travel += std::fabs(m.y - last_y);
                last_y = m.y;
                if (travel < 10.0f && inside) lit = row_at(m.y);
            }
            if (tracking && io.MouseReleased[0]) {
                tracking = false;
                std::printf("[strip] browse release travel=%.0f inside=%d\n", travel, (int)inside);
                if (travel < 10.0f && inside) {
                    int i = row_at(m.y);
                    if (i >= 0) { pick(i); state = CLOSED; }
                }
            }
        }
        scroll = std::max(0.0f, std::min(max_scroll, scroll));

        panel_bg(dl, a, b, 14.0f);
        dl->PushClipRect(ImVec2(a.x, view_top), ImVec2(b.x, view_bot), true);
        for (int i = 0; i < count; i++) {
            const float y0 = view_top + i * kStripRow - scroll;
            if (y0 + kStripRow < view_top || y0 > view_bot) continue;
            const ImVec2 r0(a.x + kStripPad, y0 + 2.0f), r1(b.x - kStripPad, y0 + kStripRow - 2.0f);
            ImU32 icol = kTextRail, tcol = kText;
            if (i == cur && editing) {
                dl->AddRectFilled(r0, r1, kAccent, g_dos ? 0.0f : 11.0f);
                if (g_dos) icol = tcol = cga::black; else icol = tcol = IM_COL32_WHITE;
            } else if (i == lit) {
                dl->AddRectFilled(r0, r1, g_dos ? cga::dark_gray : with_alpha(kAccent, 0.35f),
                                  g_dos ? 0.0f : 11.0f);
            }
            const ImVec2 ic(r0.x + kStripRow * 0.5f, (r0.y + r1.y) * 0.5f);
            if (g_dos) draw_pixel_icon(dl, list[i].icon, ic, 2.0f, icol);
            else       draw_icon(dl, list[i].icon, ic, 30.0f, icol);
            ImVec2 ts = text_size(UiFont::Sans, 17.0f, list[i].name);
            text_at(dl, UiFont::Sans, 17.0f, ImVec2(r0.x + kStripRow + 6.0f, ic.y - ts.y * 0.5f),
                    tcol, list[i].name);
        }
        dl->PopClipRect();
        // A sliver of scrollbar so it reads as "there's more" when it doesn't all fit.
        if (max_scroll > 0.0f) {
            const float vh = view_bot - view_top;
            const float th = vh * vh / content_h, ty = view_top + (vh - th) * (scroll / max_scroll);
            dl->AddRectFilled(ImVec2(b.x - 5.0f, ty), ImVec2(b.x - 2.0f, ty + th), kDivider, 2.0f);
        }
        if (state == CLOSED) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
    return state != CLOSED;
}

constexpr float kModsPx = 102.0f;  // touch mode: modifier buttons' size when there's room
constexpr float kRailTouchK = 1.5f; // touch mode: the brush button's (always-grown) scale
float g_mods_px = 0.0f;       // touch mode: the on-screen modifier buttons' size
bool  g_strip_open = false;   // touch mode: the brush strip is down this frame
float g_brush_top = 0.0f;     // the brush panel's top edge at REST size
float g_status_top = 0.0f;    // the status panel's top edge (it never moves)
float g_rail_right = 0.0f;    // the rail's right edge (the touch brush button is 1.5x wide)
float g_brush_left = 0.0f;    // the brush panel's left edge
float g_rail_bottom = 0.0f;   // the rail's bottom edge this frame, for brush_panel's fit check
float g_file_bottom = kEdge;  // the file bar's bottom edge; the rail starts below it
float g_modes_bottom = 0.0f;  // the mode bar's, at REST size: it's wider than the rail
float g_cmd_bottom = 64.0f;   // the command bar's bottom edge at REST size; the retopo dock hangs under it

// A tab hanging off the dock's edge beside a rail button (whose top-left is btn_at):
// 88% of a rail button, its top a fifth of the way down the button so it hangs a
// little below it, and tucked partly under the dock's edge — drawn on the background
// list so the dock panel and its button paint over the tucked part, with the click
// target on the part that shows. Clicked, `strip` grows its picker out of the dock edge
// at the tab's height (true while it shows); otherwise `face` draws the tab's content.
void side_tab(ImVec2 btn_at, float edge, const char* popup, const char* tip,
              const std::function<bool(ImVec2)>& strip,
              const std::function<void(ImDrawList*, ImVec2, float)>& face) {
    const float bs = kRailBtn * 0.88f, tuck = 10.0f, vis = bs - tuck;
    const float top = btn_at.y + kRailBtn * 0.22f, cy = top + bs * 0.5f;
    char win[48]; std::snprintf(win, sizeof win, "##tab%s", popup);
    ImGui::SetNextWindowPos(ImVec2(edge, top), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::Begin(win, nullptr, kPanelFlags);
    ImVec2 pos = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton("##tabBtn", ImVec2(vis + 4.0f, bs));
    bool hovered = ImGui::IsItemHovered();
    bool held = ImGui::IsItemActive();
    float s = spring(ImGui::GetItemID(), held ? 0.92f : (hovered ? 1.06f : 1.0f), held ? 1400.0f : 520.0f);
    if (clicked) ImGui::OpenPopup(popup);
    if (!strip(ImVec2(edge + 6.0f, cy))) {
        face(ImGui::GetBackgroundDrawList(), ImVec2(edge - tuck + bs * 0.5f, cy), bs * s);
        if (hovered) tooltip(ImVec2(pos.x, pos.y), ImVec2(pos.x + vis, pos.y + bs), TipSide::Right, tip, nullptr);
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void rail(InputState& input, int win_h, const AlphaLibrary* alpha_lib) {
    (void)win_h;
    BrushType current = input.current_brush;
    const bool smooth_on = input.is_smooth_active();
    const auto mode = input.interaction_mode;
    const bool editing = mode == InputState::InteractionMode::EDIT;
    int brush_count = 0;
    const RailBrush* brushes = rail_brushes(input, &brush_count);

    // Modes — "what am I doing" — are their own horizontal dock under the file bar;
    // the brush rail hangs below it.
    static DockGrow modes_dock;
    dock_pre(modes_dock, input.touch_mode);
    if (!begin_panel("##mModes", ImVec2(kEdge, g_file_bottom + 12.0f), ImVec2(0, 0),
                     ImVec2(5 * g_k, 5 * g_k), 2.0f * g_k, 14.0f * g_k)) {
        dock_post(modes_dock);
        end_panel();
        return;
    }
    dock_hit(modes_dock, input.touch_mode);
    BtnOpts o;
    o.look = Look::Rail; o.side = TipSide::Below; o.icon_px = 22.0f;

    // Keys come from the live bindings (see KeyAction) so a rebind shows up here.
    // The corner badge only fits a short key, and an unbound one shows none.
    auto corner = [&](KeyAction a) -> const char* {
        const char* k = input.key_label(a);
        return input.keybinds[(int)a].bound() && std::strlen(k) <= 3 ? k : nullptr;
    };
    o.on = editing && !input.paint_mode; o.tip = "Sculpt";
    o.key = input.key_label(KeyAction::MODE_SCULPT); o.corner = corner(KeyAction::MODE_SCULPT);
    if (icon_button("mSculpt", Icon::ModeSculpt, kRailBtn, o))
        input.enter_sculpt_mode();
    o.on = input.object_mode(); o.tip = "Object";
    o.key = input.key_label(KeyAction::MODE_OBJECT); o.corner = corner(KeyAction::MODE_OBJECT);
    ImGui::SameLine();
    if (icon_button("mObject", Icon::ModeInsert, kRailBtn, o))
        input.enter_object_mode();
    ImGui::SameLine();
    // Where the button of the brush the alpha serves sits (Draw, Mask or the paint
    // brush, all in the brush column). y < 0 = no alpha tile this frame.
    // alpha_edge: the right edge of the dock that button is in.
    ImVec2 alpha_at(0.0f, -1.0f);
    float alpha_edge = 0.0f;
    o.on = editing && input.paint_mode; o.tip = "Paint";
    o.key = input.key_label(KeyAction::MODE_PAINT); o.corner = corner(KeyAction::MODE_PAINT);
    // Going into Paint or out of it turns its colours once round, slowing to a stop where
    // they started; no other mode change moves them. On the clock, not per frame, so a
    // heavy scene's slow frames don't stretch it.
    static float swirl = 0.0f, swirl_from = 0.0f;
    static double swirl_t0 = -10.0;
    static bool was_paint = o.on;
    if (was_paint != o.on) {
        was_paint = o.on;
        swirl_from = swirl;          // mid-turn: carry on from there
        swirl_t0 = ImGui::GetTime();
    }
    {
        const float t = std::min(1.0f, (float)((ImGui::GetTime() - swirl_t0) / 1.2)), u = 1.0f - t;
        const float to = swirl_from > 0.5f ? 2.0f : 1.0f;
        swirl = std::fmod(swirl_from + (to - swirl_from) * (1.0f - u * u * u), 1.0f);
        if (t < 1.0f) input.wake_requested = true;   // just past the 1 s idle tail: finish the turn
        else          swirl = 0.0f;
    }
    o.swirl = swirl;
    const bool paint_hit = icon_button("mPaint", Icon::ModePaint, kRailBtn, o);
    o.swirl = -1.0f;
    if (paint_hit)
        input.enter_paint_mode();
    ImGui::SameLine();
    o.on = input.retopo_tools_on(); o.tip = "Retopo";
    o.key = input.key_label(KeyAction::MODE_RETOPO); o.corner = corner(KeyAction::MODE_RETOPO);
    if (icon_button("mRetopo", Icon::ModeRetopo, kRailBtn, o))
        input.enter_retopo_mode();
    ImGui::SameLine();
    o.on = input.uv_on(); o.tip = "UV";
    o.key = input.key_label(KeyAction::MODE_UV); o.corner = corner(KeyAction::MODE_UV);
    if (icon_button("mUv", Icon::ModeUv, kRailBtn, o))
        input.enter_uv_mode();
    dock_post(modes_dock);
    // Rest height: a grown modes dock covers the rail instead of shoving it down.
    const float modes_bottom = ImGui::GetWindowPos().y +
        (modes_dock.rest.y > 0.0f ? modes_dock.rest.y : ImGui::GetWindowSize().y);
    g_modes_bottom = modes_bottom;
    end_panel();

    // UV mode's rail: the seam brush (chalk: mark), Cut (scissors), which turns the marks
    // into seams and unwraps, and Weld, which joins marked seams back. Cut and Weld are
    // actions, not tools to switch to.
    if (input.uv_on()) {
        if (!begin_panel("##mRail", ImVec2(kEdge, modes_bottom + 12.0f), ImVec2(0, 0),
                         ImVec2(5, 5), 2.0f, 14.0f)) {
            end_panel();
            return;
        }
        o.side = TipSide::Right;
        o.on = true; o.tip = "Mark edges: brush over them, double-click a loop, Shift+Ctrl+click a path. Ctrl unmarks, a click off the model drops them";
        o.key = nullptr; o.corner = nullptr;
        icon_button("uvMark", Icon::UvSeamMark, kRailBtn, o);
        o.on = false; o.tip = "Cut the marked seams and unwrap";
        o.key = input.key_label(KeyAction::UV_SEAM_CUT); o.corner = corner(KeyAction::UV_SEAM_CUT);
        if (icon_button("uvCut", Icon::UvSeamCut, kRailBtn, o)) input.uv_seams_cut_requested = true;
        o.tip = "Weld the marked seams back into plain edges and unwrap";
        o.key = input.key_label(KeyAction::UV_SEAM_WELD); o.corner = corner(KeyAction::UV_SEAM_WELD);
        if (icon_button("uvWeld", Icon::UvSeamWeld, kRailBtn, o)) input.uv_seams_weld_requested = true;
        o.key = nullptr; o.corner = nullptr;
        g_rail_bottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y;
        g_rail_right = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x;
        g_strip_open = false;
        end_panel();
        return;
    }

    // The touch rail is one brush button, drawn at its grown size from the start
    // (kRailTouchK): no grow tap, the first tap already opens the strip. The desktop
    // rail is mouse-only and stays at 1.
    g_k = input.touch_mode ? kRailTouchK : 1.0f;
    if (!begin_panel("##mRail", ImVec2(kEdge, modes_bottom + 12.0f), ImVec2(0, 0),
                     ImVec2(5 * g_k, 5 * g_k), 2.0f * g_k, 14.0f * g_k)) {
        g_k = 1.0f;
        end_panel();
        return;
    }
    o.side = TipSide::Right;

    // Object mode's dock: Select, Move, Insert (its shape on a tab beside it, picked like
    // an alpha), Scale and Rotate. None of the brushes, nothing a brush owns.
    if (input.object_mode()) {
        using IM = InputState::InteractionMode;
        using OT = InputState::ObjectTool;
        const bool sel = mode == IM::SELECT;
        o.on = sel && input.object_tool == OT::SELECT;
        o.tip = "Select: click to pick, drag to move, right-drag to scale, Q / E turn";
        o.key = input.key_label(KeyAction::OBJ_SELECT); o.corner = corner(KeyAction::OBJ_SELECT);
        if (icon_button("oSelect", Icon::ModeSelect, kRailBtn, o)) {
            input.interaction_mode = IM::SELECT; input.object_tool = OT::SELECT;
        }
        o.on = sel && input.object_tool == OT::MOVE;
        o.tip = "Move: drag an arm along its axis, a corner across two, the centre ring in the view";
        o.key = input.key_label(KeyAction::OBJ_MOVE); o.corner = corner(KeyAction::OBJ_MOVE);
        if (icon_button("oMove", Icon::BrushMove, kRailBtn, o)) {
            input.interaction_mode = IM::SELECT; input.object_tool = OT::MOVE;
        }
        const ImVec2 insert_at = ImGui::GetCursorScreenPos();
        o.on = mode == IM::INSERT; o.tip = "Insert: click the model to place, drag to size and turn, Ctrl to cut";
        o.key = input.key_label(KeyAction::OBJ_INSERT); o.corner = corner(KeyAction::OBJ_INSERT);
        if (icon_button("oInsert", Icon::ModeInsert, kRailBtn, o)) input.interaction_mode = IM::INSERT;
        o.on = sel && input.object_tool == OT::SCALE;
        o.tip = "Scale: drag an arm for one axis, a corner for two, the centre ring for all";
        o.key = input.key_label(KeyAction::OBJ_SCALE); o.corner = corner(KeyAction::OBJ_SCALE);
        if (icon_button("oScale", Icon::ObjScale, kRailBtn, o)) {
            input.interaction_mode = IM::SELECT; input.object_tool = OT::SCALE;
        }
        o.on = sel && input.object_tool == OT::ROTATE;
        o.tip = "Rotate: drag a ring to turn about its axis, Shift for 5 degree steps";
        o.key = input.key_label(KeyAction::OBJ_ROTATE); o.corner = corner(KeyAction::OBJ_ROTATE);
        if (icon_button("oRotate", Icon::ObjRotate, kRailBtn, o)) {
            input.interaction_mode = IM::SELECT; input.object_tool = OT::ROTATE;
        }
        o.key = nullptr; o.corner = nullptr;
        g_k = 1.0f;
        g_rail_bottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y;
        g_rail_right = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x;
        g_strip_open = false;
        const float edge = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x;
        end_panel();
        const KitPart& part = kit_library().part(input.insert_part);
        side_tab(insert_at, edge, "##shapepick", part.name.c_str(),
                 [&](ImVec2 at) { return part_picker_popup(input, at); },
                 [&](ImDrawList* bg, ImVec2 c, float sz) {
                     draw_part_tile(bg, ImVec2(c.x - sz * 0.5f, c.y - sz * 0.5f), sz, part);
                 });
        return;
    }

    // Retopo has its own dock: its tools stand where the brushes were, and nothing a
    // brush owns (alpha swatch, smooth) comes along.
    if (mode == InputState::InteractionMode::RETOPO) {
        o.on = true; o.tip = "Draw polygon strips";
        o.key = input.key_label(KeyAction::RETOPO_DRAW); o.corner = corner(KeyAction::RETOPO_DRAW);
        using RT = InputState::RetopoTool;
        o.on = !smooth_on && input.retopo_tool == RT::DRAW;
        if (icon_button("rDraw", Icon::RetopoPencil, kRailBtn, o)) {
            input.clear_smooth_lock();
            input.retopo_tool = RT::DRAW;
        }
        o.on = !smooth_on && input.retopo_tool == RT::CUT; o.tip = "Cut";
        o.key = input.key_label(KeyAction::RETOPO_CUT); o.corner = corner(KeyAction::RETOPO_CUT);
        if (icon_button("rCut", Icon::RetopoCut, kRailBtn, o)) {
            input.clear_smooth_lock();
            input.retopo_tool = RT::CUT;
        }
        o.on = !smooth_on && input.retopo_tool == RT::ERASE; o.tip = "Erase edges";
        o.key = input.key_label(KeyAction::RETOPO_ERASE); o.corner = corner(KeyAction::RETOPO_ERASE);
        if (icon_button("rErase", Icon::RetopoErase, kRailBtn, o)) {
            input.clear_smooth_lock();
            input.retopo_tool = RT::ERASE;
        }
        o.on = !smooth_on && input.retopo_tool == RT::GRAB; o.tip = "Grab polygon strips";
        o.key = input.key_label(KeyAction::RETOPO_GRAB); o.corner = corner(KeyAction::RETOPO_GRAB);
        if (icon_button("rGrab", Icon::BrushMove, kRailBtn, o)) {
            input.clear_smooth_lock();
            input.retopo_tool = RT::GRAB;
        }
        o.on = !smooth_on && input.retopo_tool == RT::WAND; o.tip = "Wand: click a hole, pick a fill";
        o.key = input.key_label(KeyAction::RETOPO_WAND); o.corner = corner(KeyAction::RETOPO_WAND);
        if (icon_button("rWand", Icon::RetopoWand, kRailBtn, o)) {
            input.clear_smooth_lock();
            input.retopo_tool = RT::WAND;
        }
        o.on = !smooth_on && input.retopo_tool == RT::CONTOUR; o.tip = "Contours: drag along a limb";
        o.key = input.key_label(KeyAction::RETOPO_CONTOUR); o.corner = corner(KeyAction::RETOPO_CONTOUR);
        if (icon_button("rContour", Icon::RetopoContour, kRailBtn, o)) {
            input.clear_smooth_lock();
            input.retopo_tool = RT::CONTOUR;
        }
        o.on = !smooth_on && input.retopo_tool == RT::POINTS; o.tip = "Points: click four, get a quad";
        o.key = input.key_label(KeyAction::RETOPO_POINTS); o.corner = corner(KeyAction::RETOPO_POINTS);
        if (icon_button("rPoints", Icon::RetopoPoints, kRailBtn, o)) {
            input.clear_smooth_lock();
            input.retopo_tool = RT::POINTS;
        }
        // Partial quad retopo: off to Sculpt with the Mask brush; the part masked is laid as quads into a new
        // island from the panel that floats by it (draw_partial_retopo_panel).
        o.on = false; o.tip = "Partial quad retopo: mask a part of the sculpt, get it as quads";
        o.key = nullptr; o.corner = nullptr;
        if (icon_button("rPatch", Icon::RetopoPatch, kRailBtn, o)) {
            input.clear_smooth_lock();
            input.partial_retopo = true;
            input.enter_sculpt_mode();
            input.switch_brush(BrushType::MASK);
        }
        o.on = !smooth_on && input.retopo_tool == RT::MASK; o.tip = "Mask: Ctrl unmasks, Shift softens the edge";
        o.key = input.key_label(KeyAction::RETOPO_MASK); o.corner = corner(KeyAction::RETOPO_MASK);
        if (icon_button("rMask", Icon::BrushMask, kRailBtn, o)) {
            input.clear_smooth_lock();
            input.retopo_tool = RT::MASK;
        }
        // Smooth evens out the built quads; same keys as the sculpt Smooth.
        ImFont* mono = F(UiFont::MonoMedium);
        o.on = smooth_on; o.tip = "Smooth polygon strips";
        o.key = "Shift Shift";
        o.corner = (mono && mono->IsGlyphInFont(0x21E7)) ? "\xE2\x87\xA7\xE2\x87\xA7" : "SS";
        if (icon_button("rSmooth", Icon::BrushSmooth, kRailBtn, o)) {
            if (!input.smooth_locked) { input.smooth_locked = true; input.sync_live_settings(); }
            else input.clear_smooth_lock();
        }
        g_k = 1.0f;
        g_rail_bottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y;
        g_rail_right = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x;
        g_strip_open = false;
        end_panel();
        return;
    }

    bool strip_open = false;
    // One brush button (Smooth toggles the lock; the rest pick the brush), in whichever
    // column it lands.
    auto rail_button = [&](const RailBrush& b, const char* shift2) {
        o.tip = b.name;
        if (b.type == BrushType::SMOOTH) {
            o.on = smooth_on && editing;
            o.key = "Shift Shift"; o.corner = shift2;
            if (icon_button(b.id, b.icon, kRailBtn, o)) {
                if (!input.smooth_locked) {
                    // Same two lines as the double-tap-Shift path in input.cpp.
                    input.smooth_locked = true;
                    input.sync_live_settings();
                } else {
                    input.clear_smooth_lock();
                }
            }
            return;
        }
        const bool on = rail_brush_on(input, b, smooth_on);
        if (on) alpha_at = ImGui::GetCursorScreenPos();
        o.on = editing && on;
        o.key = input.key_label(b.key); o.corner = corner(b.key);
        if (icon_button(b.id, b.icon, kRailBtn, o)) rail_pick(input, b);
    };
    constexpr int kMaxRailRows = 24;
    float row_y[kMaxRailRows] = {};
    int fit = brush_count;   // brushes in the first column; the rest wrap (desktop only)
    if (input.touch_mode) {
        alpha_at = ImGui::GetCursorScreenPos();
        strip_open = touch_brush_picker(input, o, smooth_on, editing);
    } else {
        // Shift-Shift: the glyph if the face has it, else spelled out.
        ImFont* mono = F(UiFont::MonoMedium);
        const char* shift2 = (mono && mono->IsGlyphInFont(0x21E7)) ? "\xE2\x87\xA7\xE2\x87\xA7" : "SS";
        // The column stops above the Tool Options panel (pinned bottom left, under it);
        // what doesn't fit goes to a second column to its right, bottom-aligned, so the
        // last brushes sit beside the last ones of the first. The panel's top is last
        // frame's (it draws after the rail); it only moves when the window does.
        const float step = kRailBtn + 2.0f;   // a button plus the rail's item gap
        fit = brush_count;
        if (g_brush_top > 0.0f) {
            const float limit = g_brush_top - 12.0f - 5.0f;   // the gap, the rail's padding
            float y = ImGui::GetCursorScreenPos().y;
            for (int bi = 0; bi < brush_count; bi++) {
                if (brushes[bi].type == BrushType::SMOOTH) y += 7.0f + 2.0f;   // its divider
                if (y + kRailBtn > limit) { fit = std::max(1, bi); break; }
                y += step;
            }
        }
        for (int bi = 0; bi < fit; bi++) {
            const RailBrush& b = brushes[bi];
            if (b.type == BrushType::SMOOTH) hdivider(kRailBtn, 10.0f, kDividerLo, 7.0f);
            if (bi < kMaxRailRows) row_y[bi] = ImGui::GetCursorScreenPos().y;
            rail_button(b, shift2);
        }
    }

    g_k = 1.0f;
    g_rail_bottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y;
    g_rail_right = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x;
    g_strip_open = strip_open;
    alpha_edge = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x;
    end_panel();

    // The wrapped brushes: their own small dock against the rail's right edge, each
    // button on the row of the first-column button it sits beside.
    if (fit < brush_count) {
        const int k = brush_count - fit;
        const int first = std::max(0, fit - k);   // the column-1 row the wrap starts on
        auto wrap_y = [&](int r) {                // row r's y; past column 1, keep stepping
            const int last = std::min(fit, kMaxRailRows) - 1;
            return r <= last ? row_y[r] : row_y[last] + (float)(r - last) * (kRailBtn + 2.0f);
        };
        const float rail_edge = alpha_edge;
        if (begin_panel("##mRail2", ImVec2(rail_edge, wrap_y(first) - 5.0f), ImVec2(0, 0),
                        ImVec2(5, 5), 2.0f, 14.0f)) {
            ImFont* mono = F(UiFont::MonoMedium);
            const char* shift2 = (mono && mono->IsGlyphInFont(0x21E7)) ? "\xE2\x87\xA7\xE2\x87\xA7" : "SS";
            const float x0 = ImGui::GetCursorScreenPos().x;
            const ImVec2 was_at = alpha_at;
            for (int j = 0; j < k; j++) {
                ImGui::SetCursorScreenPos(ImVec2(x0, wrap_y(first + j)));
                rail_button(brushes[fit + j], shift2);
            }
            const float edge2 = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x;
            // The alpha tab hangs off whichever dock edge is free at its row: this one's
            // when its button wrapped here, or sits on a row this dock covers.
            const bool moved = alpha_at.x != was_at.x || alpha_at.y != was_at.y;
            const float top2 = wrap_y(first) - 5.0f;
            if (moved || (alpha_at.y >= top2 - 1.0f && alpha_at.y < top2 + k * (kRailBtn + 2.0f)))
                alpha_edge = edge2;
            g_rail_right = edge2;
        }
        end_panel();
    }

    // Current alpha (stamp), beside the button of the brush it serves — Draw, Mask or
    // Paint only. Closed, it is just the swatch: 88% of a rail button, its top a fifth
    // of the way down the button so it hangs a little below it, and tucked partly
    // under the dock's edge — drawn on the background list so the dock panel and its
    // button paint over the tucked part, with the click target on the part that
    // shows. Clicked, the picker strip grows out of the dock edge at the swatch's
    // height, and retracts the same way after a pick. The tip just says what it is;
    // the alpha names show in the strip.
    // The bucket's sidecard is the same swatch, showing its fill pattern instead.
    // The picker has neither.
    const bool alpha_brush = brush_uses_alpha(current) &&
                             !(current == BrushType::PAINT &&
                               (input.bucket_active || input.color_pick_active ||
                                input.paint_blend_active));   // Blend smears, no stamp
    const bool bucket = current == BrushType::PAINT && input.bucket_active;
    const AlphaLibrary* lib = bucket ? &fill_patterns() : alpha_lib;
    if (editing && !smooth_on && (alpha_brush || bucket) && lib && lib->count() > 0
        && alpha_at.y >= 0.0f) {
        const char* popup = bucket ? "##patternpick" : "##alphapick";
        const int active = bucket ? input.fill_pattern : input.active_alpha;
        side_tab(alpha_at, alpha_edge, popup, bucket ? "Fill Pattern" : "Brush Alpha",
                 [&](ImVec2 at) { return bucket ? pattern_picker_popup(input, at, true)
                                                : alpha_picker_popup(input, alpha_lib, at, true); },
                 [&](ImDrawList* bg, ImVec2 c, float sz) {
                     int ai = std::max(0, std::min(active, lib->count() - 1));
                     const AlphaEntry& e = lib->get(ai);
                     draw_alpha_preview(bg, ImVec2(c.x - sz * 0.5f, c.y - sz * 0.5f), sz, e.preview, true,
                                        e.is_decal() ? e.preview_rgb : nullptr);
                 });
    }
}

// File menu, dropped from the name in the top-left panel (modern skin). Opening it
// reads the recent list and the autosave folder once; nothing is scanned per frame.
// New / Recents / Recover ask first only when there is unsaved work (st.dirty), and
// reuse the Quit dialog (quit_to_new) and the drop prompt (drop_recover) to do it.
void file_menu(InputState& input, const SkinStats& st, ImVec2 at) {
    static std::vector<std::string> recents;
    static std::vector<AutosaveFile> leftovers;
    static bool was_open = false;
    static bool have_recs = false;
    const bool open = ImGui::IsPopupOpen("##filemenu");
    if (open && !was_open) {
        recents = recents_list();
        leftovers = autosave_leftovers();
        have_recs = recorder::value("have_recs", recorder::available() && recorder::have_recordings()) != 0.0;
        // A replay shows the lists as they were (a click lands on the same row).
        recorder::strings("recents", recents);
        std::vector<std::string> lo;
        for (const AutosaveFile& f : leftovers) lo.push_back(f.path + "\t" + std::to_string(f.mtime) + "\t" + f.label);
        recorder::strings("leftovers", lo);
        if (recorder::replaying()) {
            leftovers.clear();
            for (const std::string& s : lo) {
                AutosaveFile f;
                const size_t a = s.find('\t'), b = s.find('\t', a + 1);
                if (a == std::string::npos || b == std::string::npos) continue;
                f.path = s.substr(0, a);
                f.mtime = std::atoll(s.substr(a + 1, b - a - 1).c_str());
                std::snprintf(f.label, sizeof(f.label), "%s", s.c_str() + b + 1);
                leftovers.push_back(f);
            }
        }
    }
    was_open = open;
    auto open_path = [&](const std::string& path, bool recover) {
        std::snprintf(input.drop_path, sizeof(input.drop_path), "%s", path.c_str());
        input.drop_recover = recover;
        if (st.dirty) input.drop_confirm_pending = true;
        else          input.drop_open_requested = true;
        input.wake_requested = true;
    };
    auto base_name = [](const std::string& p) {
        const size_t s = p.find_last_of("/\\");
        return s == std::string::npos ? p : p.substr(s + 1);
    };
    ImGui::SetNextWindowPos(at, ImGuiCond_Always, ImVec2(0, 0));
    ImGui::SetNextWindowSizeConstraints(ImVec2(220, 0), ImVec2(FLT_MAX, FLT_MAX));
    if (!begin_skin_popup("##filemenu", ImVec2(10, 10))) return;
    if (ImGui::MenuItem("New")) {
        if (st.dirty) { input.quit_requested = true; input.quit_to_new = true; }
        else          input.new_project_requested = true;
    }
    // The file bar's Open button, as a menu row (the dialog asks before dropping unsaved work).
    if (ImGui::MenuItem("Open...", input.key_label(KeyAction::OPEN))) input.import_dialog_active = true;
#ifndef __EMSCRIPTEN__
    // Submenus are their own popup windows: give them the solid dropdown backing,
    // or they'd draw see-through (begin_skin_popup clears PopupBg for its glass).
    ui_skin_push_dropdown_bg();
    const bool rec_open = ImGui::BeginMenu("Recents");
    ImGui::PopStyleColor();
    if (rec_open) {
        if (recents.empty()) ImGui::TextDisabled("No recent projects");
        for (size_t i = 0; i < recents.size(); i++) {
            ImGui::PushID((int)i);
            if (ImGui::MenuItem(base_name(recents[i]).c_str())) open_path(recents[i], false);
            if (ImGui::IsItemHovered()) ui_set_tip("%s", recents[i].c_str());
            ImGui::PopID();
        }
        ImGui::EndMenu();
    }
    ui_skin_push_dropdown_bg();
    const bool rcv_open = ImGui::BeginMenu("Recover");
    ImGui::PopStyleColor();
    if (rcv_open) {
        if (leftovers.empty()) ImGui::TextDisabled("Nothing to recover");
        else ImGui::TextDisabled("Autosaves of sessions that ended unsaved");
        for (size_t i = 0; i < leftovers.size(); i++) {
            ImGui::PushID((int)(100 + i));
            if (ImGui::MenuItem(leftovers[i].label)) open_path(leftovers[i].path, true);
            if (ImGui::IsItemHovered()) ui_set_tip("%s", leftovers[i].path.c_str());
            ImGui::PopID();
        }
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Save", input.key_label(KeyAction::SAVE))) {
        if (save_as_held(input)) input.save_as_requested = true;
        else                     input.save_requested = true;
    }
    if (ImGui::MenuItem("Save As...", input.key_label(KeyAction::SAVE_AS))) input.save_as_requested = true;
    if (ImGui::MenuItem("Save numbered copy")) input.save_incremental_requested = true;
    if (ImGui::IsItemHovered()) ui_skin_menu_tip("Saves under the next free number, beside the file");
    // Session recorder (special projects): input since launch, kept for a replay that shows a bug as it happened.
    if (recorder::available()) {
        ImGui::Separator();
        if (!recorder::recording()) {
            if (ImGui::MenuItem("Record")) {
                recorder::start();
                std::snprintf(input.notification, sizeof(input.notification), "Recording: File > Stop recording to save it");
                input.notification_timer = 3.0f;
            }
            if (ImGui::IsItemHovered())
                ui_set_tip("Records everything from here until Stop (and from launch, so a replay\n"
                                  "starts from the same state). Saved under ~/.local/share/chisel/recordings");
        } else if (ImGui::MenuItem("Stop recording")) input.rec_stop_requested = true;
        if (have_recs && ImGui::MenuItem("Play back last recording")) {
            std::string msg;
            const bool ok = recorder::play_last(msg);
            std::snprintf(input.notification, sizeof(input.notification), "%s%.400s", ok ? "Replaying in a new window: " : "", msg.c_str());
            input.notification_timer = 4.0f;
        }
    }
#endif
    ImGui::Separator();
    if (ImGui::MenuItem("About")) input.about_open = true;
#ifndef __EMSCRIPTEN__
    ImGui::Separator();
    // Same as the window's X: closes at once when everything is saved, else asks.
    if (ImGui::MenuItem("Exit")) input.close_requested = true;
#endif
    end_skin_popup();
}

void file_panel(InputState& input, const SkinStats& st) {
    static DockGrow dock;
    dock_pre(dock, input.touch_mode);
    const float k = g_k;
    if (!begin_panel("##mFile", ImVec2(kEdge, kEdge), ImVec2(0, 0),
                     ImVec2(4 * k, 4 * k), 2.0f * k, 12.0f * k)) { dock_post(dock); end_panel(); return; }
    dock_hit(dock, input.touch_mode);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float bb = kBarBtn * k;
    char name[64];
    project_name(name, sizeof name, st.project_path);
    const bool unsaved = !st.project_path || !*st.project_path;
    if (g_dos) {
        // Board D: yellow CHISEL brand, the name, a light-red * while unsaved.
        ImVec2 bs = text_size(UiFont::SansSemibold, 16.0f, "CHISEL");
        ImVec2 ns = text_size(UiFont::Sans, 16.0f, name);
        float w = 10.0f + bs.x + 18.0f + ns.x + (unsaved ? 6.0f + 16.0f : 0.0f) + 8.0f;
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(w, bb));
        float ty = p.y + (bb - 16.0f) * 0.5f;
        text_at(dl, UiFont::SansSemibold, 16.0f, ImVec2(p.x + 10.0f, ty), cga::yellow, "CHISEL");
        text_at(dl, UiFont::Sans, 16.0f, ImVec2(p.x + 10.0f + bs.x + 18.0f, ty), cga::white, name);
        if (unsaved)
            text_at(dl, UiFont::Sans, 16.0f, ImVec2(p.x + 10.0f + bs.x + 18.0f + ns.x + 6.0f, ty),
                    cga::light_red, "*");
    } else {
    // The name is the File menu's button: a hover tint and a small chevron say so.
    ImVec2 ns = text_size(UiFont::SansSemibold, 14.0f * k, name);
    ImVec2 us = text_size(UiFont::Sans, 11.0f * k, "unsaved");
    const float chev_w = 14.0f * k;
    float w = (10.0f + 8.0f) * k + ns.x + (unsaved ? (6.0f + 10.0f) * k + us.x : 0.0f) + chev_w;
    ImVec2 p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("##fileName", ImVec2(w, bb));
    const bool hov = ImGui::IsItemHovered();
    const bool menu_open = ImGui::IsPopupOpen("##filemenu");
    if (hov || menu_open)
        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + bb), IM_COL32(255, 255, 255, menu_open ? 30 : 18),
                          rad(8.0f * k));
    text_at(dl, UiFont::SansSemibold, 14.0f * k, ImVec2(p.x + 10.0f * k, p.y + (bb - ns.y) * 0.5f), kText, name);
    if (unsaved) {
        float x = p.x + 10.0f * k + ns.x + 6.0f * k;
        dl->AddCircleFilled(ImVec2(x + 3.0f * k, p.y + bb * 0.5f), 3.0f * k, kUnsaved, 12);
        text_at(dl, UiFont::Sans, 11.0f * k, ImVec2(x + 10.0f * k, p.y + (bb - us.y) * 0.5f), kUnsaved, "unsaved");
    }
    {
        const float cx = p.x + w - 12.0f * k, cy = p.y + bb * 0.5f;
        dl->AddTriangleFilled(ImVec2(cx - 3.5f * k, cy - 1.5f * k), ImVec2(cx + 3.5f * k, cy - 1.5f * k),
                              ImVec2(cx, cy + 2.5f * k), hov || menu_open ? kText : kMuted);
    }
    if (hov && !menu_open) tooltip(p, ImVec2(p.x + w, p.y + bb), TipSide::Below, "File", nullptr);
    if (clicked) ImGui::OpenPopup("##filemenu");
    }
    vdivider();

    BtnOpts o;
    o.tip = kSaveTip; o.key = input.key_label(KeyAction::SAVE);
    if (icon_button("fSave", Icon::CmdSave, kBarBtn, o)) {
        if (save_as_held(input)) input.save_as_requested = true;
        else                     input.save_requested = true;
    }
    ImGui::SameLine();
    o.tip = "Save numbered copy"; o.key = nullptr;
    if (icon_button("fSaveInc", Icon::CmdSaveCopy, kBarBtn, o)) input.save_incremental_requested = true;
    ImGui::SameLine();
    o.tip = "Open"; o.key = input.key_label(KeyAction::OPEN);
    if (icon_button("fOpen", Icon::CmdOpen, kBarBtn, o)) input.import_dialog_active = true;
    ImGui::SameLine();
    o.tip = "Export"; o.key = input.key_label(KeyAction::EXPORT);
    if (icon_button("fExport", Icon::CmdExport, kBarBtn, o)) input.export_dialog_active = true;
    dock_post(dock);
    // The rest height, so a grown file bar doesn't push the modes dock down.
    g_file_bottom = ImGui::GetWindowPos().y + (dock.rest.y > 0.0f ? dock.rest.y : ImGui::GetWindowSize().y);
    if (!g_dos) file_menu(input, st, ImVec2(ImGui::GetWindowPos().x, g_file_bottom + 8.0f));
    end_panel();
}

// The dyntopo button's drop-down, hung under it while the pointer is on either (a short
// grace covers the gap between them). On/off is the button; this has every other setting:
// the detail in three stops, on the same quad-size scale the old meter used
// (InputState::dyntopo_feel; Low = x1.87 the surrounding quads, Mid = x1.2, the default,
// High = x0.77), then the rows of draw_dyntopo_settings.
constexpr const char* kDynDrop = "##mDynDrop";
static void dyntopo_drop(InputState& input, ImVec2 btn, float bb, bool btn_hover, float win_w) {
    static bool open = false;
    static double left_at = 0.0;
    if (btn_hover) { open = true; left_at = 0.0; }
    if (!open) return;
    static const float kStops[3] = {0.25f, 0.5f, 0.75f};
    static const char* kNames[3] = {"Low", "Mid", "High"};
    // Which stop the current size is nearest to (on the log scale the sizes live on).
    int cur = 0;
    {
        // set_dyntopo_feel's sizes at the three stops (0.25 / 0.5 / 0.75).
        static const float kSizes[3] = {1.2f * std::sqrt(2.9f / 1.2f), 1.2f, 1.2f * std::sqrt(0.5f / 1.2f)};
        float best = 1e9f;
        for (int i = 0; i < 3; i++) {
            const float d = std::fabs(std::log(input.quad_dyntopo_size / kSizes[i]));
            if (d < best) { best = d; cur = i; }
        }
    }
    const float w = std::max(180.0f, ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x
                                         + ImGui::CalcTextSize(kDyntopoQuadsLabel).x);
    const float half = w * 0.5f + 14.0f;   // under the button, but never off the window's edge
    const float cx = std::max(kEdge + half, std::min(btn.x + bb * 0.5f, win_w - kEdge - half));
    bool over = false, held = false;
    if (begin_panel(kDynDrop, ImVec2(cx, btn.y + bb + 4.0f), ImVec2(0.5f, 0.0f),
                    ImVec2(14, 10), 6.0f, 12.0f)) {
        // In front of every dock it hangs over (the Meshes dock sits right under the bar).
        ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        ImDrawList* dl = ImGui::GetWindowDrawList();
        {   // Heading: the name, and whether it's on (the button switches it).
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(w, 20.0f));
            if (ImGui::IsItemHovered()) ui_skin_menu_tip("%s", kDyntopoTip);
            text_at(dl, UiFont::SansSemibold, 13.0f, ImVec2(p.x, p.y + 2.0f), kText, "Dynamic topology");
            const char* st = input.quad_dyntopo ? "On" : "Off";
            const ImVec2 ss = text_size(UiFont::Mono, 12.0f, st);
            text_at(dl, UiFont::Mono, 12.0f, ImVec2(p.x + w - ss.x, p.y + 3.0f),
                    input.quad_dyntopo ? kAccent : kMuted, st);
        }
        {   // Detail: a track with three stops; click or drag snaps to the nearest.
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float h = 38.0f, ty = p.y + 12.0f;
            const float pad = std::max(16.0f, text_size(UiFont::Sans, 12.0f, kNames[2]).x * 0.5f);   // the end labels fit
            ImGui::InvisibleButton("##dynDetail", ImVec2(w, h));
            const bool hov = ImGui::IsItemHovered();
            if (ImGui::IsItemActive()) {
                const float t = (ImGui::GetIO().MousePos.x - (p.x + pad)) / (w - 2.0f * pad);
                const int pick = std::max(0, std::min(2, (int)std::floor(t * 2.0f + 0.5f)));
                if (pick != cur) {
                    const bool was = input.quad_dyntopo;   // the detail never switches it
                    input.set_dyntopo_feel(kStops[pick]);
                    input.quad_dyntopo = was;
                    cur = pick;
                }
            }
            const ImU32 on_col = input.quad_dyntopo ? kAccent : kMuted;
            const float x0 = p.x + pad, x1 = p.x + w - pad;
            dl->AddLine(ImVec2(x0, ty), ImVec2(x1, ty), kBorder, 3.0f);
            for (int i = 0; i < 3; i++) {
                const float x = x0 + (x1 - x0) * (float)i * 0.5f;
                dl->AddCircleFilled(ImVec2(x, ty), i == cur ? 7.0f : 4.0f,
                                    i == cur ? on_col : (hov ? kText : kMuted));
                const ImVec2 ls = text_size(UiFont::Sans, 12.0f, kNames[i]);
                text_at(dl, UiFont::Sans, 12.0f, ImVec2(x - ls.x * 0.5f, ty + 10.0f),
                        i == cur ? kText : kMuted, kNames[i]);
            }
        }
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 7.0f));   // the menu's rhythm
        draw_dyntopo_settings(input, w);
        ImGui::PopStyleVar();
        over = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        const ImGuiContext& g = *ImGui::GetCurrentContext();
        held = g.ActiveId != 0 && g.ActiveIdWindow == ImGui::GetCurrentWindow();
    }
    end_panel();
    // Closes a moment after the pointer is off both (not mid-drag, nor while a value is
    // being typed); frames keep coming meanwhile, so it closes on time even when nothing
    // else is moving.
    if (btn_hover || over || held) { left_at = 0.0; return; }
    const double now = ImGui::GetTime();
    if (left_at == 0.0) left_at = now;
    if (now - left_at > 0.3) { open = false; left_at = 0.0; }
    else input.wake_requested = true;
}

void command_panel(InputState& input, int win_w, int win_h, MultiresInfo mres, const SkinStats& st) {
    static DockGrow dock;
    dock_pre(dock, input.touch_mode);
    const float k = g_k, bb = kBarBtn * k;
    if (!begin_panel("##mCmd", ImVec2((float)win_w - kEdge, kEdge), ImVec2(1, 0),
                     ImVec2(4 * k, 4 * k), 2.0f * k, 12.0f * k)) { dock_post(dock); end_panel(); return; }
    dock_hit(dock, input.touch_mode, kDynDrop);
    BtnOpts o;
    o.tip = "Undo"; o.key = input.key_label(KeyAction::UNDO);
    if (icon_button("cUndo", Icon::CmdUndo, kBarBtn, o)) input.undo_requested = true;
    ImGui::SameLine();
    o.tip = "Redo"; o.key = input.key_label(KeyAction::REDO);
    if (icon_button("cRedo", Icon::CmdRedo, kBarBtn, o)) input.redo_requested = true;
    vdivider();

    // Subdivision stepper: − / L6 / 9 over the triangle count / +.
    o.enabled = input.mesh_locked;
    o.tip = "Subdivision down"; o.key = input.key_label(KeyAction::LEVEL_DOWN);
    if (icon_button("cLvlDn", Icon::CmdMinus, kBarBtn, o)) input.level_switch_delta = -1;
    ImGui::SameLine(0.0f, 2.0f * k);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        const float w = 64.0f * k;
        char lv[16], mx[16], tris[24];
        if (g_dos) {
            // 16 px cells are wide: "L4/9" in light green, the tri count at 8 px below.
            if (mres.locked) std::snprintf(lv, sizeof lv, "L%d/%d", st.level, mres.lmax);
            else             std::snprintf(lv, sizeof lv, "L%d", st.level);
            fmt_k(tris, sizeof tris, st.tris);
            std::strncat(tris, " TRIS", sizeof tris - std::strlen(tris) - 1);
            for (char* c = tris; *c; c++) *c = (char)std::toupper((unsigned char)*c);
            ImVec2 a = text_size(UiFont::Mono, 16.0f, lv), t = text_size(UiFont::Mono, 8.0f, tris);
            const float wd = std::max(80.0f * k, std::max(a.x, t.x) + 8.0f);
            ImGui::Dummy(ImVec2(wd, bb));
            float top = p.y + (bb - 16.0f - 4.0f - 8.0f) * 0.5f;
            text_at(dl, UiFont::Mono, 16.0f, ImVec2(p.x + (wd - a.x) * 0.5f, top), cga::light_green, lv);
            text_at(dl, UiFont::Mono, 8.0f, ImVec2(p.x + (wd - t.x) * 0.5f, top + 20.0f), cga::light_gray, tris);
        } else {
        // "SubDiv" small on top, the level big under it ("L2/5", the top level dimmed).
        // The tri count lives in the status panel; this only says where on the stack you are.
        const float ws = 48.0f * k;
        ImGui::Dummy(ImVec2(ws, bb));
        std::snprintf(lv, sizeof lv, "L%d", st.level);
        if (mres.locked) std::snprintf(mx, sizeof mx, "/%d", mres.lmax);
        else mx[0] = '\0';
        (void)tris; (void)w;
        const char* cap = "SubDiv";
        ImVec2 c = text_size(UiFont::Sans, 12.0f * k, cap);
        ImVec2 a = text_size(UiFont::MonoMedium, 14.0f * k, lv);
        ImVec2 b = text_size(UiFont::MonoMedium, 14.0f * k, mx);
        float top = p.y + (bb - (c.y + a.y - 1.0f * k)) * 0.5f;
        text_at(dl, UiFont::Sans, 12.0f * k, ImVec2(p.x + (ws - c.x) * 0.5f, top), kMuted, cap);
        float x0 = p.x + (ws - (a.x + b.x)) * 0.5f;
        text_at(dl, UiFont::MonoMedium, 14.0f * k, ImVec2(x0, top + c.y - 1.0f * k), kText, lv);
        text_at(dl, UiFont::MonoMedium, 14.0f * k, ImVec2(x0 + a.x, top + c.y - 1.0f * k), kDim, mx);
        }
    }
    ImGui::SameLine(0.0f, 2.0f * k);
    o.tip = "Subdivision up"; o.key = input.key_label(KeyAction::LEVEL_UP);
    if (icon_button("cLvlUp", Icon::CmdPlus, kBarBtn, o)) input.level_switch_delta = +1;
    o.enabled = true;
    ImGui::SameLine();
    // Dynamic topology: a click switches it, hovering drops its detail (Low / Mid / High)
    // below. It used to be the Tool Options panel's last row, shown only for the brushes
    // that reshape: the panel changed height with the brush and the rail's wrap moved.
    {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        o.on = input.quad_dyntopo;
        o.tip = nullptr; o.key = nullptr;   // the drop-down is its tooltip
        if (icon_button("cDyn", Icon::CmdDyntopo, kBarBtn, o)) input.quad_dyntopo = !input.quad_dyntopo;
        o.on = false;
        dyntopo_drop(input, at, bb, ImGui::IsItemHovered(), (float)win_w);
    }
    vdivider();

    o.tip = "SDF merge"; o.key = input.key_label(KeyAction::MERGE);
    if (icon_button("cMerge", Icon::CmdMerge, kBarBtn, o)) input.voxel_merge_confirm_pending = true;
    ImGui::SameLine();
    o.on = input.mirror_x;
    o.tip = input.mirror_x ? (input.mirror_topological ? "Mirror X: on, topological"
                                                       : "Mirror X: on, world space")
                           : "Mirror X: off";
    o.key = nullptr;   // no shortcut: the button is the one way
    if (icon_button("cMirror", Icon::ViewMirrorX, kBarBtn, o)) input.mirror_x = !input.mirror_x;
    ImGui::SameLine();
    o.on = false;
    o.tip = input.paint_visible ? "Paint shown while sculpting" : "Paint hidden while sculpting";
    o.key = nullptr;
    if (icon_button("cPaintVis", input.paint_visible ? Icon::ViewPaintShow : Icon::ViewPaintHide,
                    kBarBtn, o))
        input.paint_visible = !input.paint_visible;
    vdivider();

    // No Shortcuts button here any more: Menu > Key bindings lists every key and can
    // change them. The card still opens once on the very first launch, as a primer.
    if (!input.help_seen && !input.debug_instance) {
        input.help_seen = true;
        ImGui::OpenPopup("##helppopup");
    }
#ifdef __EMSCRIPTEN__
    o.on = false;
    o.tip = input.is_fullscreen ? "Exit fullscreen" : "Fullscreen";
    o.key = input.key_label(KeyAction::FULLSCREEN);
    if (icon_button("cFull", input.is_fullscreen ? Icon::UiFullscreenExit : Icon::UiFullscreen,
                    kBarBtn, o))
        input.fullscreen_toggle_requested = true;
    o.key = nullptr;
    ImGui::SameLine();
#endif
    o.on = ImGui::IsPopupOpen("##burgermenu");
    o.tip = "Menu";
    if (icon_button("cMenu", Icon::UiMenu, kBarBtn, o)) ImGui::OpenPopup("##burgermenu");

    // Menu state sync (see the classic islands for why each of these exists).
    static bool prev_menu_open = false;
    bool menu_open = ImGui::IsPopupOpen("##burgermenu");
    bool sync_tabs = menu_open && !prev_menu_open;
    prev_menu_open = menu_open;
    input.settings_menu_open = menu_open;

    dock_post(dock);
    float bar_bottom = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y;
    g_cmd_bottom = ImGui::GetWindowPos().y + (dock.rest.y > 0.0f ? dock.rest.y : ImGui::GetWindowSize().y);
    ImGui::SetNextWindowPos(ImVec2((float)win_w - kEdge, bar_bottom + 8.0f), ImGuiCond_Always,
                            ImVec2(1, 0));
    ImGui::SetNextWindowSizeConstraints(ImVec2(300, 0), ImVec2(FLT_MAX, (float)win_h - bar_bottom - 24.0f));
    if (begin_skin_popup("##burgermenu", ImVec2(16, 16))) {
        draw_settings_menu_items(input, mres, sync_tabs);
        end_skin_popup();
    }
    draw_help_popup(input, win_w, win_h);
    end_panel();
}

void set_feel(InputState& in, int which, float t);   // below, shared with the 2000s tracks

// One row of the brush-settings stack (which: 0 size, 1 strength, 2 hardness,
// 3 spacing; retopo's 4 rings, 5 density), `w` wide: key badge, label, value at the right edge, and a bar underneath.
// The whole row is the hit area: click or drag anywhere on it to set the value by where
// the pointer sits across it, as on the 2000s tracks. The value is applied before the
// row is drawn, so the bar shows this frame's value. A click springs the bar to its new
// width; a drag pins it to the pointer exactly.
// k scales the whole row (the touch-mode panel doubles when tapped); live = false
// lays it out and draws it but ignores presses, so the tap that grows the panel
// can't also set a value.
void meter_widget(const char* id, InputState& in, int which, float w, float k = 1.0f, bool live = true) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    const float h = (g_dos ? 20.0f : 30.0f) * k;
    ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool held = live && ImGui::IsItemActive();
    const bool lit = held || ImGui::IsItemHovered();
    const bool dragging = held && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f);
    if (held) set_feel(in, which, (ImGui::GetIO().MousePos.x - p.x) / w);

    static const char* keys[7]   = {"S", "W", "A", "O", "A", "W", ""};
    const char* labels[7] = {"Size", "Strength", "Hardness", spacing_name(in.live_brush_slot()), "Rings", "Density", "Dynamic topology"};
    const float vals[7] = {in.brush_size / 500.0f, in.brush_strength,
                           in.brush_hardness, in.brush_spacing,
                           (float)(in.retopo_rings - 1) / 7.0f, (in.retopo_density - 0.1f) / 1.9f,
                           in.dyntopo_feel()};
    char value[16];
    if (which == 0)      std::snprintf(value, sizeof value, "%.0f", in.brush_size);
    else if (which == 4) std::snprintf(value, sizeof value, "%d", in.retopo_rings);
    else if (which == 5) std::snprintf(value, sizeof value, "%.1fx", in.retopo_density);
    else if (which == 6 && !in.quad_dyntopo) std::snprintf(value, sizeof value, "Off");
    else                 std::snprintf(value, sizeof value, "%.0f%%", vals[which] * 100.0f);

    if (g_dos) {
        // Board D: "S Size  70" — cyan key, gray label, green value, no bar.
        char lab[24]; std::snprintf(lab, sizeof lab, " %s", labels[which]);
        const float fpx = 16.0f * k;
        ImVec2 ks = text_size(UiFont::Mono, fpx, keys[which]);
        ImVec2 v = text_size(UiFont::Mono, fpx, value);
        const float ty = p.y + (h - fpx) * 0.5f;
        if (lit) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), cga::dark_gray);
        text_at(dl, UiFont::Mono, fpx, ImVec2(p.x, ty), cga::light_cyan, keys[which]);
        text_at(dl, UiFont::Mono, fpx, ImVec2(p.x + ks.x, ty), cga::light_gray, lab);
        text_at(dl, UiFont::Mono, fpx, ImVec2(p.x + w - v.x, ty), cga::light_green, value);
        return;
    }
    // key badge (none for a meter without a hold key: its label starts at the edge)
    float lx = p.x;
    if (keys[which][0]) {
        ImVec2 b0(p.x, p.y + 2.0f * k), b1(p.x + 16.0f * k, p.y + 18.0f * k);
        dl->AddRect(b0, b1, IM_COL32(255, 255, 255, 51), 4.0f * k);
        ImVec2 ks = text_size(UiFont::Mono, 10.0f * k, keys[which]);
        text_at(dl, UiFont::Mono, 10.0f * k, ImVec2(b0.x + (16.0f * k - ks.x) * 0.5f, b0.y + (16.0f * k - ks.y) * 0.5f), kText, keys[which]);
        lx += 24.0f * k;
    }
    ImVec2 ls = text_size(UiFont::Sans, 13.0f * k, labels[which]);
    text_at(dl, UiFont::Sans, 13.0f * k, ImVec2(lx, p.y + 10.0f * k - ls.y * 0.5f), kText, labels[which]);
    ImVec2 vs = text_size(UiFont::Mono, 13.0f * k, value);
    text_at(dl, UiFont::Mono, 13.0f * k, ImVec2(p.x + w - vs.x, p.y + 10.0f * k - vs.y * 0.5f), kText, value);
    const float target = std::max(0.0f, std::min(1.0f, vals[which]));
    const ImGuiID sid = ImGui::GetID(id);
    if (dragging) spring_reset(sid, target);
    // A hold-key (S/W/A/O) drag leaves the bar where it was; on release it springs to
    // the new value at twice the click speed (4x the stiffness, same damping).
    static bool after_key[7] = {};
    float pct;
    if (in.slider_mode != InputState::SliderMode::NONE && g_springs[sid].init) {
        after_key[which] = true;
        pct = g_springs[sid].x;
    } else {
        // Same damping as before, ~2.25x the stiffness: the same overshoot in 2/3 the time.
        pct = spring(sid, target, after_key[which] ? 2340.0f : 585.0f, 0.6f);
        const Spring& sp = g_springs[sid];
        if (std::fabs(sp.x - target) < 1e-4f && std::fabs(sp.v) < 1e-3f) after_key[which] = false;
    }
    pct = std::max(0.0f, std::min(1.0f, pct));
    float y = p.y + h - 4.0f * k;
    dl->AddRectFilled(ImVec2(p.x, y), ImVec2(p.x + w, y + 3.0f * k),
                      IM_COL32(255, 255, 255, lit ? 56 : 26), 2.0f * k);
    // Size wears the ring's own colour, so it moves with Hardness like the cursor does.
    ImU32 col = kText;
    if (which == 0 && in.uv_on()) {
        col = IM_COL32(255, 50, 40, 255);        // the seam brush's ring, red as the seams
    } else if (which == 0 && in.interaction_mode == InputState::InteractionMode::RETOPO) {
        col = IM_COL32(0x00, 0xFF, 0x41, 255);   // retopo's ring is matrix green (main.cpp)
    } else if (which == 0) {
        float rgb[3];
        brush_cursor_rgb(in.brush_hardness, rgb);
        col = IM_COL32((int)(rgb[0] * 255.0f), (int)(rgb[1] * 255.0f), (int)(rgb[2] * 255.0f), 255);
    }
    if (pct > 0.0f) dl->AddRectFilled(ImVec2(p.x, y), ImVec2(p.x + w * pct, y + 3.0f * k), col, 2.0f * k);
}

// A small text label laid out as an item (so SameLine works around it).
void label_item(UiFont f, float px, ImU32 col, const char* s, float min_w = 0.0f, float h = 30.0f) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 ts = text_size(f, px, s);
    ImGui::Dummy(ImVec2(std::max(ts.x, min_w), h));
    text_at(ImGui::GetWindowDrawList(), f, px, ImVec2(p.x, p.y + (h - ts.y) * 0.5f), col, s);
}

float g_brush_right = 0.0f;   // readout's right edge, for options/status placement
float g_opts_right  = 0.0f;   // tool-options panel's right edge, 0 when it isn't up

// The brush readout, stacked: a heading, then one row per setting. Bottom-left,
// flush with the rail's left edge, under it; Object mode reuses the slot for its
// hints.
float brush_panel(InputState& input, int win_h) {
    const auto mode = input.interaction_mode;
    // Touch mode: narrow at rest (a landscape phone is short and wide, and the panel
    // ate a big bite of it), and a tap doubles the whole thing so the meters are easy
    // to set with a finger; a tap anywhere else shrinks it back. While big it holds
    // the mouse, so that closing tap never lands on the model as a dab.
    static bool big = false;
    const bool can_grow = input.touch_mode && mode == InputState::InteractionMode::EDIT;
    if (!can_grow) big = false;
    const float k = big ? 2.0f : 1.0f;
    const float w = (input.touch_mode ? (g_dos ? 208.0f : 150.0f) : (g_dos ? 272.0f : 196.0f)) * k;
    float panel_h = 0.0f;
    // Under the rail only when it fits there; a short window puts it back beside the
    // rail. Judged on the TALLEST rail and panel seen at this window height (the alpha
    // row comes and goes with the brush, the panel shrinks in Insert/Select), so
    // switching brush can't make it hop between the two spots.
    static float rail_max = 0.0f, panel_max = 0.0f;
    static int seen_h = -1;
    if (win_h != seen_h) { rail_max = panel_max = 0.0f; seen_h = win_h; }
    rail_max = std::max(rail_max, g_rail_bottom);
    // Touch mode: the modifier buttons stack under the rail too, so "under" needs room
    // for them as well, and "beside" has to clear their column, not just the rail's.
    // Desktop: always under, pinned bottom left (the rail wraps to clear it instead).
    const bool under = !input.touch_mode || rail_max + 12.0f <= (float)win_h - kEdge - panel_max;
    // Beside the rail means beside its real width: the touch brush button is 1.5x.
    const float x = under ? kEdge : std::max(kEdge + kRailW, g_rail_right) + kEdge;
    g_brush_left = x;
    // Grown, it is opaque and on top of everything (the docks it covers, the options
    // and status panels); nothing else moves for it — they all read its rest size.
    g_dock_solid = big;
    const bool open = begin_panel("##mBrush", ImVec2(x, (float)win_h - kEdge), ImVec2(0, 1),
                                  ImVec2(14, 12), g_dos ? 4.0f : 8.0f, 12.0f);
    g_dock_solid = false;
    if (!open) { end_panel(); return 0.0f; }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // Heading: the name in the title colour, an optional muted suffix after it.
    auto heading = [&](const char* name, const char* rest) {
        const float px = (g_dos ? 16.0f : 14.0f) * k, rpx = (g_dos ? 16.0f : 13.0f) * k;
        const char* nm = title_case(name);
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImVec2 ns = text_size(UiFont::SansSemibold, px, nm);
        ImGui::Dummy(ImVec2(w, (g_dos ? 22.0f : 24.0f) * k));
        float cy = p.y + (g_dos ? 22.0f : 24.0f) * k * 0.5f;
        text_at(dl, UiFont::SansSemibold, px, ImVec2(p.x, cy - ns.y * 0.5f), title_col(), nm);
        if (rest) {
            ImVec2 rs = text_size(UiFont::Sans, rpx, rest);
            text_at(dl, UiFont::Sans, rpx, ImVec2(p.x + ns.x, cy - rs.y * 0.5f), kMuted, rest);
        }
    };
    auto hint = [&](const char* s) { label_item(UiFont::Sans, 12.0f, kMuted, s, 0.0f, g_dos ? 18.0f : 16.0f); };
    if (mode == InputState::InteractionMode::INSERT) {
        heading(kit_library().part(input.insert_part).name.c_str(), nullptr);
        hint("Click: one more like the last");
        hint("Drag: out sizes, round turns");
        hint(kit_library().part(input.insert_part).cut ? "Ctrl: add instead of cut" : "Ctrl: cut instead of add");
        hint("Wheel while held: depth");
        hint("Q / E: next part");
        hint("Esc: back to Select");
    } else if (input.uv_on()) {
        heading("Seams", nullptr);
        meter_widget("##mS", input, 0, w, k, !can_grow || big);
        hint("Drag: mark the edges under the brush");
        hint("Double-click: mark a loop");
        hint("Shift+Ctrl+click: mark a path");
        hint("Ctrl+drag: unmark");
        hint("C: cut the marked, W: weld them");
        char pk[48];
        std::snprintf(pk, sizeof pk, "%s: pin the island", input.key_label(KeyAction::UV_PIN));
        hint(pk);
        hint("Click off the model: drop the marks");
    } else if (mode == InputState::InteractionMode::RETOPO) {
        // Size for every tool: the band as drawn, or the reach of Grab / Smooth. Drawing
        // also plans the next stroke: Rings (A) and Density (W).
        const bool smoothing = input.is_smooth_active();
        const bool drawing = !smoothing && input.retopo_tool == InputState::RetopoTool::DRAW;
        const bool cutting = !smoothing && input.retopo_tool == InputState::RetopoTool::CUT;
        const bool masking = input.retopo_tool == InputState::RetopoTool::MASK;
        heading(masking ? (smoothing ? "Soften the mask edge" : "Mask")
                : smoothing ? "Smooth polygon strips"
                : input.retopo_tool == InputState::RetopoTool::GRAB ? "Grab polygon strips"
                : input.retopo_tool == InputState::RetopoTool::ERASE ? "Erase edges"
                : input.retopo_tool == InputState::RetopoTool::WAND ? "Wand"
                : input.retopo_tool == InputState::RetopoTool::CONTOUR ? "Contours"
                : input.retopo_tool == InputState::RetopoTool::POINTS ? "Points"
                : cutting ? "Cut" : "Draw polygon strips", nullptr);
        const bool wand = !smoothing && input.retopo_tool == InputState::RetopoTool::WAND;
        const bool contour = !smoothing && input.retopo_tool == InputState::RetopoTool::CONTOUR;
        const bool points = !smoothing && input.retopo_tool == InputState::RetopoTool::POINTS;
        // Cut and Contours draw a bare line and the wand only clicks: no width, so no Size either.
        if (cutting) hint("Drag a line across the quads");
        else if (contour) { hint("Drag along a limb"); hint("Rings go round it, bridged"); hint("A joint: a heartbeat in the line"); hint("Just one, mid-line: a kneecap"); hint("Scroll: more or fewer rings"); }
        else if (points) { hint("Click four points: a quad"); hint("Three, then the first again: a triangle"); hint("On a vertex: it's shared"); hint("Click a point again: gone"); }
        else if (wand) { hint("Click a hole"); hint("Hover a fill to see it"); hint("Click it to keep it"); }
        else meter_widget("##mS", input, 0, w, k, !can_grow || big);
        if (!smoothing && input.retopo_tool == InputState::RetopoTool::GRAB) {
            hint("Click an edge, then drag it");
            hint("Double-click: its loop");
            hint("Shift+Ctrl+click: vertex to vertex");
        }
        if (!smoothing && input.retopo_tool == InputState::RetopoTool::ERASE) {
            hint("The edge nearest the centre goes");
            hint("Ctrl: the whole face goes");
        }
        if (masking) {
            hint("Frozen for Grab, Smooth, Erase");
            hint("Ctrl: unmask");
            hint("Shift: soften the edge");
            hint("Ctrl+I invert, Ctrl+A clear");
        }
        if (drawing) {
            meter_widget("##mRings", input, 4, w, k, !can_grow || big);
            meter_widget("##mDensity", input, 5, w, k, !can_grow || big);
        }
    } else if (mode == InputState::InteractionMode::SELECT
               && input.object_tool == InputState::ObjectTool::MOVE) {
        heading("Move", nullptr);
        hint("Drag an arm: along it");
        hint("Drag a corner: across those two");
        hint("Drag the centre ring: in the view");
    } else if (mode == InputState::InteractionMode::SELECT
               && input.object_tool == InputState::ObjectTool::SCALE) {
        heading("Scale", nullptr);
        hint("Drag an arm: that axis");
        hint("Drag a corner: those two");
        hint("Drag the centre ring: all");
    } else if (mode == InputState::InteractionMode::SELECT
               && input.object_tool == InputState::ObjectTool::ROTATE) {
        heading("Rotate", nullptr);
        hint("Drag a ring: turn about it");
        hint("Shift: 5 degree steps");
        hint("Q / E: about the view");
    } else if (mode == InputState::InteractionMode::SELECT) {
        heading("Select", nullptr);
        hint("Click to pick");
        hint("Drag to move");
        hint("Right-drag to scale");
        hint("Q / E rotate");
    } else {
        heading(input.brush_name(), " - Tool Options");
        static const char* ids[4] = {"##mS", "##mW", "##mA", "##mO"};
        for (int i = 0; i < 4; i++) meter_widget(ids[i], input, i, w, k, !can_grow || big);
    }
    if (can_grow) {
        const ImGuiIO& io = ImGui::GetIO();
        const bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        if (io.MouseClicked[0]) big = over;
        if (big) {
            ImGui::SetNextFrameWantCaptureMouse(true);
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
            g_any_dock_big = true;
        }
    }
    // Rest geometry, kept from the last frames it was small (auto-resize lags a frame,
    // so a couple of frames after shrinking are skipped too).
    static ImVec2 rest_size(0, 0);
    static int small_frames = 0;
    small_frames = big ? 0 : small_frames + 1;
    if (small_frames > 2 || rest_size.x <= 0.0f) rest_size = ImGui::GetWindowSize();
    panel_h = rest_size.y;
    if (!big) panel_max = std::max(panel_max, panel_h);   // the grown panel mustn't move the dock
    g_brush_right = x + rest_size.x;
    g_brush_top = (float)win_h - kEdge - rest_size.y;
    end_panel();
    return panel_h;
}

// Tool options: what the current tool needs beyond the four meters. Bottom-aligned
// just right of the brush readout; absent when there is nothing to show.
void options_panel(InputState& input, int win_h) {
    g_opts_right = 0.0f;
    const BrushType current = input.current_brush;
    const bool smooth_on = input.is_smooth_active();
    const bool editing = input.interaction_mode == InputState::InteractionMode::EDIT;
    const bool paint_on = editing && current == BrushType::PAINT && !smooth_on;
    const bool stipple_on = editing && current == BrushType::STIPPLE && !smooth_on;
    if (!paint_on && !stipple_on) return;   // Clay's Melt moved to the Brush properties window

    if (!begin_panel("##mOpts", ImVec2(g_brush_right + 12.0f, (float)win_h - kEdge), ImVec2(0, 1),
                     ImVec2(12, 8), 8.0f, 12.0f)) { end_panel(); return; }
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 7));
    if (stipple_on) draw_stipple_options(input.stipple, true);
    if (paint_on && input.paint_stipple_active) {
        draw_stipple_options(input.paint_stipple, true, true);
        ImGui::SameLine(0.0f, 16.0f);
    }
    if (paint_on) {
        Grow g = grow_begin();
        const bool to_colour = chip("Colour", !input.paint_target_density);
        grow_end(g, "Colour");
        if (to_colour) input.paint_target_density = false;
        if (ImGui::IsItemHovered()) ui_set_tip("Paint albedo");
        ImGui::SameLine(0.0f, 4.0f);
        g = grow_begin();
        const bool to_density = chip("Density", input.paint_target_density);
        grow_end(g, "Density");
        if (to_density) {
            input.paint_target_density = true;
            input.bucket_active = false;   // the bucket fills colour only
            input.color_pick_active = false;
        }
        if (ImGui::IsItemHovered())
            ui_set_tip("Paint remesh density (green = coarse, red = dense; Ctrl lowers)");
        ImGui::SameLine(0.0f, 12.0f);
        if (!input.paint_target_density) {
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(10, 10));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 7.0f);
            g = grow_begin();
            ImGui::ColorEdit3("##paintA", input.paint_color,
                              ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
            grow_end(g, "##paintA");
            ImGui::SameLine(0.0f, 4.0f);
            g = grow_begin();
            ImGui::ColorEdit3("##paintB", input.paint_color_alt,
                              ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
            grow_end(g, "##paintB");
            ImGui::PopStyleVar(2);
            ImGui::SameLine(0.0f, 10.0f);
            const bool armed = input.color_pick_active || input.bucket_active;
            const bool grad = input.fill_pattern == kFillGradient;
            label_item(UiFont::Sans, 12.0f, armed ? kTintText : kMuted,
                       input.color_pick_active ? "Picking... click the model"
                       : input.bucket_active && grad ? "Drag from main colour to second  \xC2\xB7  Ctrl erases"
                       : input.bucket_active   ? "Click to fill  \xC2\xB7  Ctrl erases"
                                               : "X swap  \xC2\xB7  C pick  \xC2\xB7  right-click: wheel");
            // A tiling pattern's turn. Its repeat is the bucket's Size (the ring shows
            // one tile), its edge the Hardness, how strongly it lands the Strength.
            if (input.bucket_active && !grad && input.fill_pattern != kFillSolid) {
                ImGui::SameLine(0.0f, 14.0f);
                label_item(UiFont::Sans, 13.0f, kMuted, "Rotate", 0.0f, 30.0f);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(110.0f);
                g = grow_begin();
                ImGui::SliderFloat("##fillAngle", &input.fill_angle, 0.0f, 180.0f, "%.0f\xC2\xB0");
                grow_end(g, "##fillAngle");
                if (ImGui::IsItemHovered()) ui_set_tip("Pattern rotation");
            }
            if (input.bucket_active) {
                ImGui::SameLine(0.0f, 14.0f);
                g = grow_begin();
                ImGui::Checkbox("Stop at paint", &input.bucket_paint_walls);
                grow_end(g, "Stop at paint");
                if (ImGui::IsItemHovered())
                    ui_set_tip("Paint unlike the colour you click walls the fill in, like the mask");
            }
        } else {
            ImGui::SetNextItemWidth(170.0f);
            g = grow_begin();
            ImGui::SliderFloat("##densCoarse", &input.density_coarse_mult, 1.0f, 4.0f, "green: edge x%.2f");
            grow_end(g, "##densCoarse");
            if (ImGui::IsItemHovered()) ui_set_tip("Remesh edge length where painted green (coarse)");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(170.0f);
            g = grow_begin();
            ImGui::SliderFloat("##densFine", &input.density_fine_mult, 0.2f, 1.0f, "red: edge x%.2f");
            grow_end(g, "##densFine");
            if (ImGui::IsItemHovered()) ui_set_tip("Remesh edge length where painted red (dense)");
        }
    }
    ImGui::PopStyleVar();
    g_opts_right = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x;
    end_panel();
}

// File + scene readout, bottom-right: name and save state (fps opposite), then
// Tris / Verts / Level / Normals as label-value rows, then the Mirror and
// Autosmooth chips. brush_right / brush_h: the right edge of the bottom-left
// panels (brush + tool options) and the brush panel's height this frame. On a window too narrow for both side by side, this panel steps up and
// sits above the brush panel's row instead of sliding under it. It keeps its x
// either way, so the check can't flip back and forth.
void status_panel(const InputState& input, int win_w, int win_h, const SkinStats& st,
                  MultiresInfo mres, float brush_right, float brush_h) {
    // Pinned to the bottom-right corner, always. It used to lift above the brush panel
    // when they met; now it stays put and sits behind the other docks, which may draw
    // over it.
    (void)brush_right; (void)brush_h;
    const float y = (float)win_h - kEdge;
    if (!begin_panel("##mStatus", ImVec2((float)win_w - kEdge, y), ImVec2(1, 1),
                     ImVec2(14, 12), 4.0f, 12.0f)) { end_panel(); return; }
    ImGui::BringWindowToDisplayBack(ImGui::GetCurrentWindow());
    g_status_top = ImGui::GetWindowPos().y;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float w  = g_dos ? 320.0f : 236.0f;
    const float px = g_dos ? 16.0f : 12.5f, rh = g_dos ? 20.0f : 19.0f;
    const ImU32 lab_col = g_dos ? cga::light_gray : kMuted;
    const ImU32 val_col = g_dos ? cga::light_green : kText;
    char buf[48];

    // Title row: the app and its version (modern) or the file name and save state
    // (DOS, not caught up yet), fps at the right edge. The file name lives top left,
    // on the File menu's button.
    {
        char name[64];
        if (g_dos) project_name(name, sizeof name, st.project_path);
        else       std::snprintf(name, sizeof name, "Chisel Weasel");
        const bool unsaved = !st.project_path || !*st.project_path;
        const float tpx = g_dos ? 16.0f : 13.0f, th = g_dos ? 22.0f : 24.0f;
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(w, th));
        float cy = p.y + th * 0.5f;
        ImVec2 ns = text_size(UiFont::SansSemibold, tpx, name);
        text_at(dl, UiFont::SansSemibold, tpx, ImVec2(p.x, cy - ns.y * 0.5f), g_dos ? cga::white : kText, name);
        if (g_dos) {
            if (unsaved)
                text_at(dl, UiFont::Sans, 16.0f, ImVec2(p.x + ns.x + 4.0f, cy - 8.0f), cga::light_red, "*");
        } else {
            // Just the release, x.y.z: "v0.3.8-24-gdc1baf1" reads as "v0.3.8".
            // The full build string stays in File > About for bug reports.
            char ver[24];
            std::snprintf(ver, sizeof ver, "%s", st.version ? st.version : "dev");
            if (char* dash = std::strchr(ver, '-')) *dash = '\0';
            float x = p.x + ns.x + 8.0f;
            ImVec2 vs = text_size(UiFont::Mono, 11.0f, ver);
            dl->AddCircleFilled(ImVec2(x + 3.0f, cy), 3.0f, kUnsaved, 12);
            text_at(dl, UiFont::Mono, 11.0f, ImVec2(x + 10.0f, cy - vs.y * 0.5f), kMuted, ver);
        }
        if (input.show_fps) {
            std::snprintf(buf, sizeof buf, g_dos ? "%.0ffps" : "%.0f fps", st.fps);
            const float fpx = g_dos ? 16.0f : 11.0f;
            ImVec2 fs = text_size(UiFont::Mono, fpx, buf);
            text_at(dl, UiFont::Mono, fpx, ImVec2(p.x + w - fs.x, cy - fs.y * 0.5f), lab_col, buf);
        }
    }

    auto row = [&](const char* label, const char* value) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(w, rh));
        ImVec2 ls = text_size(g_dos ? UiFont::Mono : UiFont::Sans, px, label);
        ImVec2 vs = text_size(UiFont::Mono, px, value);
        text_at(dl, g_dos ? UiFont::Mono : UiFont::Sans, px, ImVec2(p.x, p.y + (rh - ls.y) * 0.5f), lab_col, label);
        text_at(dl, UiFont::Mono, px, ImVec2(p.x + w - vs.x, p.y + (rh - vs.y) * 0.5f), val_col, value);
    };
    fmt_thousands(buf, sizeof buf, st.tris);
    row("Tris", buf);
    fmt_thousands(buf, sizeof buf, st.verts);
    row("Verts", buf);
    if (mres.locked) std::snprintf(buf, sizeof buf, "%d of %d", st.level, mres.lmax);
    else             std::snprintf(buf, sizeof buf, "%d", st.level);
    row("Level", buf);
    row("Normals", input.flat_shading ? "Flat" : "Interpolated");

    // Chips: Mirror (tinted while on) and Autosmooth (only while on).
    ImGui::Dummy(ImVec2(0.0f, g_dos ? 0.0f : 2.0f));
    const char* mirror = !input.mirror_x ? (g_dos ? "Mirror:Off" : "Mirror off")
                       : input.mirror_topological ? (g_dos ? "Mirror:Topo" : "Mirror \xC2\xB7 Topological")
                       : (g_dos ? "Mirror:World" : "Mirror \xC2\xB7 World");
    if (g_dos) {
        label_item(UiFont::Mono, 16.0f, input.mirror_x ? cga::light_magenta : cga::dark_gray, mirror, 0.0f, 18.0f);
        if (input.autosmooth) {
            ImGui::SameLine(0.0f, 24.0f);
            label_item(UiFont::Mono, 16.0f, cga::light_cyan, "Autosmooth", 0.0f, 18.0f);
        }
    } else {
        auto pill = [&](const char* s, ImU32 bg, ImU32 fg) {
            ImVec2 ts = text_size(UiFont::Sans, 11.0f, s);
            ImVec2 p = ImGui::GetCursorScreenPos();
            const float pw = ts.x + 16.0f, ph = 20.0f;
            ImGui::Dummy(ImVec2(pw, ph));
            dl->AddRectFilled(p, ImVec2(p.x + pw, p.y + ph), bg, ph * 0.5f);
            text_at(dl, UiFont::Sans, 11.0f, ImVec2(p.x + 8.0f, p.y + (ph - ts.y) * 0.5f), fg, s);
        };
        if (input.mirror_x) pill(mirror, kTint, kTintText);
        else                pill(mirror, IM_COL32(255, 255, 255, 14), kMuted);
        if (input.autosmooth) {
            ImGui::SameLine(0.0f, 6.0f);
            pill("Autosmooth", IM_COL32(255, 255, 255, 20), kStatus);
        }
    }
    end_panel();
}

// A toast in the panel material, on the foreground list (never steals the mouse).
void toast(const char* msg, float cx, float y, ImU32 col, float alpha) {
    if (alpha <= 0.0f) return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImVec2 ts = text_size(UiFont::Sans, 14.0f, msg);
    float maxw = ImGui::GetIO().DisplaySize.x - 2 * kEdge - 2 * 18.0f;
    if (ts.x > maxw) ts.x = maxw;
    ImVec2 a(cx - ts.x * 0.5f - 18.0f, y), b(cx + ts.x * 0.5f + 18.0f, y + ts.y + 20.0f);
    Material keep = g_mat;
    g_mat.fill_a = std::min(1.0f, g_mat.fill_a + 0.1f);
    int v0 = dl->VtxBuffer.Size;
    panel_bg(dl, a, b, 12.0f);
    g_mat = keep;
    dl->PushClipRect(ImVec2(a.x + 12, a.y), ImVec2(b.x - 12, b.y), true);
    text_at(dl, UiFont::Sans, 14.0f, ImVec2(a.x + 18.0f, a.y + 10.0f), col, msg);
    dl->PopClipRect();
    if (alpha < 1.0f)
        for (int i = v0; i < dl->VtxBuffer.Size; i++) {
            ImDrawVert& v = dl->VtxBuffer[i];
            int al = (int)(((v.col >> IM_COL32_A_SHIFT) & 0xFF) * alpha);
            v.col = (v.col & ~IM_COL32_A_MASK) | ((ImU32)al << IM_COL32_A_SHIFT);
        }
}

void notifications(InputState& input, int win_w, int win_h) {
    float dt = ImGui::GetIO().DeltaTime;
    if (input.notification_timer > 0.0f) {
        input.notification_timer = std::max(0.0f, input.notification_timer - dt);
        float a = std::min(1.0f, input.notification_timer / 0.3f);
        toast(input.notification, win_w * 0.5f,
              g_y2k ? (float)win_h - 30.0f - 60.0f : (float)win_h - kEdge - 44.0f - 56.0f,
              g_dos ? cga::light_green : kText, a);
    }
    if (input.mirror_unavailable_timer > 0.0f) {
        input.mirror_unavailable_timer = std::max(0.0f, input.mirror_unavailable_timer - dt);
        float a = std::min(1.0f, input.mirror_unavailable_timer / 0.3f);
        toast("Topological mirror not available", win_w * 0.5f, win_h * (2.0f / 3.0f), kAlert, a);
    }
}

// Hold S / W / A / O + drag: name, value and a bar just above the locked point.
void slider_hud(const InputState& input) {
    if (input.slider_mode == InputState::SliderMode::NONE) return;
    const char* name = "";
    char val[16];
    float pct = 0.0f;
    ImU32 col = kText;
    switch (input.slider_mode) {
        case InputState::SliderMode::SIZE:
            name = "Size"; std::snprintf(val, sizeof val, "%.0f", input.brush_size);
            pct = input.brush_size / 500.0f; col = kBrush; break;
        case InputState::SliderMode::STRENGTH:
            name = "Strength"; std::snprintf(val, sizeof val, "%.0f%%", input.brush_strength * 100.0f);
            pct = input.brush_strength; break;
        case InputState::SliderMode::HARDNESS:
            name = "Hardness"; std::snprintf(val, sizeof val, "%.0f%%", input.brush_hardness * 100.0f);
            pct = input.brush_hardness; break;
        case InputState::SliderMode::SPACING:
            name = spacing_name(input.slider_slot); std::snprintf(val, sizeof val, "%.0f%%", input.brush_spacing * 100.0f);
            pct = input.brush_spacing; break;
        case InputState::SliderMode::RINGS:
            name = "Rings"; std::snprintf(val, sizeof val, "%d", input.retopo_rings);
            pct = (float)(input.retopo_rings - 1) / 7.0f; break;
        case InputState::SliderMode::DENSITY:
            name = "Density"; std::snprintf(val, sizeof val, "%.1fx", input.retopo_density);
            pct = (input.retopo_density - 0.1f) / 1.9f; break;
        default: return;
    }
    pct = std::max(0.0f, std::min(1.0f, pct));
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float w = 150.0f, h = 46.0f;
    ImVec2 a((float)input.slider_start_x - w * 0.5f, (float)input.slider_start_y + 22.0f);
    ImVec2 b(a.x + w, a.y + h);
    panel_bg(dl, a, b, 10.0f);
    text_at(dl, UiFont::Sans, 13.0f, ImVec2(a.x + 12.0f, a.y + 8.0f), kMuted, name);
    ImVec2 vs = text_size(UiFont::MonoMedium, 14.0f, val);
    text_at(dl, UiFont::MonoMedium, 14.0f, ImVec2(b.x - 12.0f - vs.x, a.y + 7.0f), kText, val);
    float y = b.y - 12.0f;
    dl->AddRectFilled(ImVec2(a.x + 12.0f, y), ImVec2(b.x - 12.0f, y + 4.0f),
                      g_dos ? cga::dark_gray : IM_COL32(255, 255, 255, 26), rad(2.0f));
    dl->AddRectFilled(ImVec2(a.x + 12.0f, y), ImVec2(a.x + 12.0f + (w - 24.0f) * pct, y + 4.0f), col, rad(2.0f));
}

// ============================ Y2K skin (board E) =============================
// An homage to the docked-shelf 3D apps of the early 2000s (no copied layout or
// branding): opaque shelves on every edge, glossy two-tone tiles with a hard
// step at half height, orange for "on", and an inset bevel framing the viewport.
// The 3D view still renders full-window behind the shelves; the model sits in
// the middle, so the shelves only cover what the floating panels would.

constexpr float kTopH = 78.0f, kTitleH = 22.0f, kLeftW = 112.0f, kRightW = 94.0f, kBotH = 30.0f;

ImFont* yf(bool b) { return b ? g_y2k_bold : g_y2k_font; }
ImVec2 ysize(bool b, float px, const char* s) { return yf(b)->CalcTextSizeA(px, FLT_MAX, 0.0f, s); }

// Text with the era's 1 px drop shadow under it.
void ytext(ImDrawList* dl, bool b, float px, ImVec2 p, ImU32 col, const char* s, bool shadow = true) {
    p = ImVec2(std::floor(p.x + 0.5f), std::floor(p.y + 0.5f));
    if (shadow) dl->AddText(yf(b), px, ImVec2(p.x, p.y + 1.0f), IM_COL32(0, 0, 0, 255), s);
    dl->AddText(yf(b), px, p, col, s);
}

void vgrad(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 top, ImU32 bottom, float r = 0.0f,
           ImDrawFlags f = 0) {
    int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, IM_COL32_WHITE, r, f);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, a, ImVec2(a.x, b.y), top, bottom);
}
void hgrad(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 left, ImU32 right) {
    int v0 = dl->VtxBuffer.Size;
    dl->AddRectFilled(a, b, IM_COL32_WHITE);
    ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, a, ImVec2(b.x, a.y), left, right);
}

// Recessed well: the dark field everything "inset" sits in.
void inset(ImDrawList* dl, ImVec2 a, ImVec2 b, float r) {
    dl->AddRectFilled(a, b, y2k::well, r);
    dl->AddLine(ImVec2(a.x + r, a.y + 0.5f), ImVec2(b.x - r, a.y + 0.5f), IM_COL32(0, 0, 0, 255));
    dl->AddLine(ImVec2(a.x + r, b.y + 0.5f), ImVec2(b.x - r, b.y + 0.5f), IM_COL32(255, 255, 255, 31));
}

// The glossy two-tone tile: light-to-mid on top, a hard step at half height,
// dark-to-mid below, lit top edge. Orange when on.
void gloss_tile(ImDrawList* dl, ImVec2 a, ImVec2 b, float r, bool on, bool hovered, bool held) {
    ImU32 t0, t1, b0, b1;
    if (on)           { t0 = IM_COL32(0xFF,0xC2,0x66,255); t1 = IM_COL32(0xF7,0xA2,0x3C,255);
                        b0 = IM_COL32(0xEA,0x84,0x18,255); b1 = IM_COL32(0xD4,0x6F,0x0E,255); }
    else if (held)    { t0 = IM_COL32(0x3C,0x3C,0x40,255); t1 = IM_COL32(0x44,0x44,0x49,255);
                        b0 = IM_COL32(0x48,0x48,0x4D,255); b1 = IM_COL32(0x50,0x50,0x55,255); }
    else if (hovered) { t0 = IM_COL32(0x7C,0x7C,0x82,255); t1 = IM_COL32(0x60,0x60,0x66,255);
                        b0 = IM_COL32(0x52,0x52,0x58,255); b1 = IM_COL32(0x5A,0x5A,0x60,255); }
    else              { t0 = IM_COL32(0x6C,0x6C,0x71,255); t1 = IM_COL32(0x52,0x52,0x57,255);
                        b0 = IM_COL32(0x45,0x45,0x4A,255); b1 = IM_COL32(0x4D,0x4D,0x52,255); }
    dl->AddRectFilled(ImVec2(a.x, a.y + 1), ImVec2(b.x, b.y + 2), IM_COL32(0, 0, 0, 120), r);
    float mid = std::floor((a.y + b.y) * 0.5f);
    vgrad(dl, a, ImVec2(b.x, mid), t0, t1, r, ImDrawFlags_RoundCornersTop);
    vgrad(dl, ImVec2(a.x, mid), b, b0, b1, r, ImDrawFlags_RoundCornersBottom);
    dl->AddRect(a, b, y2k::edge, r);
    dl->AddLine(ImVec2(a.x + r, a.y + 1.5f), ImVec2(b.x - r, a.y + 1.5f),
                IM_COL32(255, 255, 255, on ? 140 : (held ? 20 : 72)));
}

// An invisible button at an absolute spot, reporting hover/held.
bool hit(const char* id, ImVec2 a, ImVec2 size, bool* hovered, bool* held, bool enabled = true) {
    ImGui::SetCursorScreenPos(a);
    if (!enabled) ImGui::BeginDisabled();
    bool c = ImGui::InvisibleButton(id, size);
    *hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
    *held = ImGui::IsItemActive();
    if (!enabled) ImGui::EndDisabled();
    return c && enabled;
}

bool begin_shelf(const char* name, ImVec2 pos, ImVec2 size) {
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const ImGuiWindowFlags f = (kPanelFlags & ~ImGuiWindowFlags_AlwaysAutoResize) |
                               ImGuiWindowFlags_NoScrollWithMouse;
    bool open = ImGui::Begin(name, nullptr, f);
    ImGui::GetWindowDrawList()->PushClipRectFullScreen();
    return open;
}
void end_shelf() {
    ImGui::GetWindowDrawList()->PopClipRect();
    ImGui::End();
    ImGui::PopStyleVar(3);
}

void apply_mode(InputState& input, int m) {
    switch (m) {
        case 0: input.enter_sculpt_mode(); break;
        case 1: input.enter_object_mode(); break;
        case 2: input.enter_paint_mode(); break;
        case 3: input.enter_retopo_mode(); break;
        case 4: input.enter_uv_mode(); break;
    }
}

// Brush feel written the way the hold-key drag writes it: the live mirror for
// this frame, and per_brush[] / brush_size_of[] as the truth.
void set_feel(InputState& in, int which, float t) {
    t = std::max(0.0f, std::min(1.0f, t));
    const BrushType slot = in.live_brush_slot();
    switch (which) {
        case 0: in.brush_size = std::max(5.0f, t * 500.0f);
                in.size_writer = "dock/track Size bar";
                in.brush_size_of[(int)in.size_slot()] = in.brush_size; break;
        case 1: in.brush_strength = std::max(0.01f, t); in.per_brush[(int)slot].strength = in.brush_strength; break;
        case 2: in.brush_hardness = std::max(0.01f, t); in.per_brush[(int)slot].hardness = in.brush_hardness; break;
        case 3: in.brush_spacing = std::max(min_spacing_for(slot), std::min(t, max_spacing_for(slot)));
                in.per_brush[(int)slot].spacing = in.brush_spacing; break;
        case 4: in.retopo_rings = 1 + (int)std::lround(t * 7.0f); break;
        case 5: in.retopo_density = 0.1f + std::round(t * 19.0f) / 10.0f; break;
        case 6: in.set_dyntopo_feel(t); break;
    }
}

// Inset track with the orange gloss fill. Click or drag anywhere on it to set.
// Returns the new 0..1 value while dragged, or -1.
float y2k_track(const char* id, ImDrawList* dl, ImVec2 a, float w, float h, float pct, const char* tip) {
    bool hv, held;
    hit(id, ImVec2(a.x, a.y - 2), ImVec2(w, h + 4), &hv, &held);
    inset(dl, a, ImVec2(a.x + w, a.y + h), 3.0f);
    float fw = std::floor(w * std::max(0.0f, std::min(1.0f, pct)));
    if (fw >= 2.0f) {
        vgrad(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(a.x + fw - 1, a.y + h - 1),
              y2k::orange_hi, IM_COL32(0xC9, 0x65, 0x0A, 255), 2.0f);
        dl->AddLine(ImVec2(a.x + 2, a.y + 1.5f), ImVec2(a.x + fw - 2, a.y + 1.5f), IM_COL32(255, 255, 255, 128));
    }
    if (hv && tip && !held) tooltip(a, ImVec2(a.x + w, a.y + h), TipSide::Below, tip, nullptr);
    if (held) return (ImGui::GetIO().MousePos.x - a.x) / w;
    return -1.0f;
}

void y2k_top(InputState& in, int W, const SkinStats& st) {
    if (!begin_shelf("##yTop", ImVec2(0, 0), ImVec2((float)W, kTopH))) { end_shelf(); return; }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float w = (float)W;
    vgrad(dl, ImVec2(0, 0), ImVec2(w, kTopH), IM_COL32(0x5D, 0x5D, 0x62, 255), IM_COL32(0x3F, 0x3F, 0x43, 255));
    dl->AddLine(ImVec2(0, kTopH - 0.5f), ImVec2(w, kTopH - 0.5f), y2k::edge);
    // Title strip.
    vgrad(dl, ImVec2(0, 0), ImVec2(w, kTitleH), IM_COL32(0x2F, 0x2F, 0x33, 255), IM_COL32(0x24, 0x24, 0x27, 255));
    dl->AddLine(ImVec2(0, kTitleH - 0.5f), ImVec2(w, kTitleH - 0.5f), y2k::edge);
    dl->AddLine(ImVec2(0, kTitleH + 0.5f), ImVec2(w, kTitleH + 0.5f), IM_COL32(255, 255, 255, 46));
    float x = 10.0f, ty = 4.0f;
    for (const char* c = "CHISEL"; *c; c++) {                       // letter-spaced wordmark
        char g[2] = {*c, 0};
        ytext(dl, true, 12.0f, ImVec2(x, ty), y2k::amber, g);
        x += ysize(true, 12.0f, g).x + 1.5f;
    }
    x += 12.0f;
    if (st.version && *st.version) {
        char v[24];
        const char* s = (*st.version == 'v' || *st.version == 'V') ? st.version + 1 : st.version;
        size_t i = 0;
        while (s[i] && s[i] != '-' && i < sizeof v - 1) { v[i] = s[i]; i++; }
        v[i] = '\0';
        ytext(dl, false, 11.0f, ImVec2(x, ty + 1), y2k::muted, v, false);
        x += ysize(false, 11.0f, v).x + 14.0f;
    }
    dl->AddLine(ImVec2(x, 5.0f), ImVec2(x, kTitleH - 5.0f), IM_COL32(0x55, 0x55, 0x55, 255));
    x += 14.0f;
    char name[64];
    project_name(name, sizeof name, st.project_path);
    ytext(dl, false, 11.0f, ImVec2(x, ty + 1), y2k::text, name);
    if (!st.project_path || !*st.project_path)
        ytext(dl, false, 11.0f, ImVec2(x + ysize(false, 11.0f, name).x + 2, ty + 1), y2k::amber, " *");
    char hint[128];
    std::snprintf(hint, sizeof hint, "Hold %s / %s / %s / %s and drag to tune the brush",
                  in.key_label(KeyAction::HOLD_SIZE), in.key_label(KeyAction::HOLD_STRENGTH),
                  in.key_label(KeyAction::HOLD_HARDNESS), in.key_label(KeyAction::HOLD_SPACING));
    ytext(dl, false, 11.0f, ImVec2(w - 10.0f - ysize(false, 11.0f, hint).x, ty + 1), y2k::muted, hint, false);

    // Slider shelf row.
    const float cy = kTitleH + (kTopH - kTitleH) * 0.5f;
    // Mode well: Sculpt / Object / Paint / Retopo / UV, the live one an orange tile.
    static const char* modes[5] = {"Sculpt", "Object", "Paint", "Retopo", "UV"};
    const char* mkeys[5] = {in.key_label(KeyAction::MODE_SCULPT), in.key_label(KeyAction::MODE_OBJECT),
                            in.key_label(KeyAction::MODE_PAINT), in.key_label(KeyAction::MODE_RETOPO),
                            in.key_label(KeyAction::MODE_UV)};
    const bool smooth_on = in.is_smooth_active();
    int mode = in.object_mode() ? 1
             : in.uv_on() ? 4
             : in.interaction_mode == InputState::InteractionMode::RETOPO ? 3
             : in.paint_mode ? 2 : 0;
    float bw[5], total = 4.0f;
    for (int i = 0; i < 5; i++) {
        bw[i] = ysize(true, 11.0f, modes[i]).x + ysize(false, 9.0f, mkeys[i]).x + 5.0f + 24.0f;
        total += bw[i] + (i ? 2.0f : 0.0f);
    }
    x = 10.0f;
    inset(dl, ImVec2(x, cy - 15), ImVec2(x + total, cy + 15), 4.0f);
    float bx = x + 2.0f;
    for (int i = 0; i < 5; i++) {
        bool hv, held;
        char id[16]; std::snprintf(id, sizeof id, "##ym%d", i);
        ImVec2 a(bx, cy - 13), b(bx + bw[i], cy + 13);
        if (hit(id, a, ImVec2(bw[i], 26), &hv, &held)) apply_mode(in, i);
        if (i == mode) gloss_tile(dl, a, b, 3.0f, true, false, false);
        else if (hv) dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, held ? 10 : 22), 3.0f);
        ImU32 tc = i == mode ? y2k::on_text : y2k::text;
        ImVec2 ns = ysize(true, 11.0f, modes[i]);
        float tx = a.x + 12.0f, tyy = cy - ns.y * 0.5f;
        ytext(dl, true, 11.0f, ImVec2(tx, tyy), tc, modes[i], i != mode);
        ytext(dl, false, 9.0f, ImVec2(tx + ns.x + 5.0f, tyy + 2.0f), with_alpha(tc, 0.75f), mkeys[i], false);
        bx += bw[i] + 2.0f;
    }
    x += total + 14.0f;

    // The four feel sliders, draggable right here (or hold the key in the viewport).
    struct S { const char* label; const char* key; float pct; char val[12]; };
    S sl[4] = {{"Size", in.key_label(KeyAction::HOLD_SIZE), in.brush_size / 500.0f, ""},
               {"Strength", in.key_label(KeyAction::HOLD_STRENGTH), in.brush_strength, ""},
               {"Hardness", in.key_label(KeyAction::HOLD_HARDNESS), in.brush_hardness, ""},
               {spacing_name(in.live_brush_slot()), in.key_label(KeyAction::HOLD_SPACING), in.brush_spacing, ""}};
    std::snprintf(sl[0].val, sizeof sl[0].val, "%.0f", in.brush_size);
    std::snprintf(sl[1].val, sizeof sl[1].val, "%.0f", in.brush_strength * 100.0f);
    std::snprintf(sl[2].val, sizeof sl[2].val, "%.0f", in.brush_hardness * 100.0f);
    std::snprintf(sl[3].val, sizeof sl[3].val, "%.0f", in.brush_spacing * 100.0f);
    const bool editing = in.interaction_mode == InputState::InteractionMode::EDIT;
    for (int i = 0; i < 4; i++) {
        const float sw = 168.0f;
        if (x + sw > w - 10.0f) break;                             // narrow window: drop what won't fit
        ytext(dl, true, 11.0f, ImVec2(x, cy - 17), y2k::text, sl[i].label);
        ytext(dl, false, 11.0f, ImVec2(x + ysize(true, 11.0f, sl[i].label).x + 5, cy - 17), y2k::muted, sl[i].key, false);
        ytext(dl, true, 11.0f, ImVec2(x + sw - ysize(true, 11.0f, sl[i].val).x, cy - 17), y2k::value, sl[i].val);
        char id[16]; std::snprintf(id, sizeof id, "##ys%d", i);
        float t = y2k_track(id, dl, ImVec2(x, cy + 1), sw, 14.0f, sl[i].pct, nullptr);
        // Retopo and the seam brush draw with the brush ring, so Size (only) stays live there.
        const bool retopo_size = i == 0 && in.interaction_mode == InputState::InteractionMode::RETOPO;
        if (t >= 0.0f && (editing || retopo_size)) set_feel(in, i, t);
        x += sw + 14.0f;
    }
    // Dynamic topology, for the brushes that change the shape (no hold key: set_feel's slot 6).
    if (in.dyntopo_brush() && x + 168.0f <= w - 10.0f) {
        const float sw = 168.0f;
        char val[12];
        if (in.quad_dyntopo) std::snprintf(val, sizeof val, "%.0f", in.dyntopo_feel() * 100.0f);
        else                 std::snprintf(val, sizeof val, "Off");
        ytext(dl, true, 11.0f, ImVec2(x, cy - 17), y2k::text, "Dynamic topology");
        ytext(dl, true, 11.0f, ImVec2(x + sw - ysize(true, 11.0f, val).x, cy - 17), y2k::value, val);
        const float t = y2k_track("##ysDyn", dl, ImVec2(x, cy + 1), sw, 14.0f, in.dyntopo_feel(), nullptr);
        if (t >= 0.0f) set_feel(in, 6, t);
        x += sw + 14.0f;
    }
    // Autosmooth checkbox.
    if (x + 120.0f <= w - 10.0f) {
        bool hv, held;
        ImVec2 ls = ysize(true, 11.0f, "Autosmooth");
        if (hit("##yAs", ImVec2(x, cy - 10), ImVec2(14 + 6 + ls.x + 18, 20), &hv, &held))
            in.autosmooth = !in.autosmooth;
        ImVec2 a(x, cy - 7), b(x + 14, cy + 7);
        inset(dl, a, b, 2.0f);
        if (in.autosmooth) {
            dl->AddLine(ImVec2(a.x + 3, a.y + 7), ImVec2(a.x + 6, a.y + 10), y2k::orange, 2.0f);
            dl->AddLine(ImVec2(a.x + 6, a.y + 10), ImVec2(a.x + 11, a.y + 3), y2k::orange, 2.0f);
        }
        ytext(dl, true, 11.0f, ImVec2(x + 20, cy - ls.y * 0.5f), hv ? IM_COL32_WHITE : y2k::text, "Autosmooth");
        ytext(dl, false, 11.0f, ImVec2(x + 20 + ls.x + 6, cy - ls.y * 0.5f), y2k::muted, in.key_label(KeyAction::AUTOSMOOTH), false);
    }
    end_shelf();
}

void y2k_left(InputState& in, int H, const AlphaLibrary* lib) {
    const float h = (float)H - kTopH - kBotH;
    if (!begin_shelf("##yLeft", ImVec2(0, kTopH), ImVec2(kLeftW, h))) { end_shelf(); return; }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    hgrad(dl, ImVec2(0, kTopH), ImVec2(kLeftW, kTopH + h), IM_COL32(0x4A, 0x4A, 0x4E, 255), IM_COL32(0x3B, 0x3B, 0x3F, 255));
    dl->AddLine(ImVec2(kLeftW - 0.5f, kTopH), ImVec2(kLeftW - 0.5f, kTopH + h), y2k::edge);
    dl->AddLine(ImVec2(0.5f, kTopH), ImVec2(0.5f, kTopH + h), IM_COL32(255, 255, 255, 31));

    const BrushType current = in.current_brush;
    const bool smooth_on = in.is_smooth_active();
    const auto mode = in.interaction_mode;
    const bool editing = mode == InputState::InteractionMode::EDIT;
    const float x0 = 8.0f, w = kLeftW - 16.0f;
    float y = kTopH + 10.0f;

    int count = 0;
    const RailBrush* brushes = rail_brushes(in, &count);
    // Not cached: the key letters are the live bindings, re-read every frame.
    auto key_of = [&](const RailBrush& b) {
        return b.type == BrushType::SMOOTH ? "SS" : in.key_label(b.key);
    };

    // The big "current tool" tile.
    {
        Icon icon = in.paint_mode ? Icon::ModePaint : Icon::BrushDraw;
        const char* nm = in.paint_mode ? "Paint" : "Draw";
        if (mode == InputState::InteractionMode::INSERT) {
            icon = in.insert_part < InputState::kInsertShapes ? kShapeIcon[in.insert_part] : Icon::ModeInsert;
            nm = kit_library().part(in.insert_part).name.c_str();
        }
        else if (mode == InputState::InteractionMode::SELECT) {
            static const Icon ti[4] = {Icon::ModeSelect, Icon::BrushMove, Icon::ObjScale, Icon::ObjRotate};
            static const char* tn[4] = {"Select", "Move", "Scale", "Rotate"};
            icon = ti[(int)in.object_tool]; nm = tn[(int)in.object_tool];
        }
        else if (in.uv_on()) { icon = Icon::ModeUv; nm = "UV"; }
        else if (mode == InputState::InteractionMode::RETOPO) { icon = Icon::ModeRetopo; nm = "Retopo"; }
        else {
            for (int i = 0; i < count; i++)
                if (rail_brush_on(in, brushes[i], smooth_on)) { icon = brushes[i].icon; nm = brushes[i].name; break; }
        }
        ImVec2 a(x0, y), b(x0 + w, y + 92);
        gloss_tile(dl, a, b, 6.0f, true, false, false);
        ImVec2 ns = ysize(true, 12.0f, nm);
        draw_icon(dl, icon, ImVec2((a.x + b.x) * 0.5f, a.y + 36), 30.0f, y2k::on_text, 2.0f);
        ytext(dl, true, 12.0f, ImVec2((a.x + b.x - ns.x) * 0.5f, a.y + 60), y2k::on_text, nm, false);
        y += 92 + 10;
    }

    const float tw = (w - 4.0f) * 0.5f, th = 44.0f;
    if (in.object_mode()) {
        // Object mode: its five tools in place of the brushes, then the Insert shapes
        // and the "+" that adds a mesh from a file.
        using IM = InputState::InteractionMode;
        using OT = InputState::ObjectTool;
        ytext(dl, true, 11.0f, ImVec2(x0 + 2, y), y2k::label, "Object Tools");
        y += 18;
        struct T { const char* id; Icon icon; const char* tip; KeyAction key; int tool; };
        static const T tools[] = {
            {"##yoSel", Icon::ModeSelect, "Select (right-drag scales)", KeyAction::OBJ_SELECT, 0},
            {"##yoMov", Icon::BrushMove,  "Move",    KeyAction::OBJ_MOVE, 1},
            {"##yoIns", Icon::ModeInsert, "Insert",  KeyAction::OBJ_INSERT, -1},
            {"##yoScl", Icon::ObjScale,   "Scale",   KeyAction::OBJ_SCALE, 2},
            {"##yoRot", Icon::ObjRotate,  "Rotate",  KeyAction::OBJ_ROTATE, 3},
        };
        for (int i = 0; i < 5; i++) {
            ImVec2 a(x0 + (i % 2) * (tw + 4.0f), y + (i / 2) * (th + 4.0f)), b(a.x + tw, a.y + th);
            bool hv, held;
            const char* key = in.key_label(tools[i].key);
            if (hit(tools[i].id, a, ImVec2(tw, th), &hv, &held)) {
                if (tools[i].tool < 0) in.interaction_mode = IM::INSERT;
                else { in.interaction_mode = IM::SELECT; in.object_tool = (OT)tools[i].tool; }
            }
            bool on = tools[i].tool < 0 ? mode == IM::INSERT
                                        : mode == IM::SELECT && (int)in.object_tool == tools[i].tool;
            gloss_tile(dl, a, b, 5.0f, on, hv, held);
            ImU32 ic = on ? y2k::on_text : IM_COL32(0xEC, 0xEC, 0xEC, 255);
            draw_icon(dl, tools[i].icon, ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f - 1), 22.0f, ic);
            ImVec2 ks = ysize(false, 9.0f, key);
            ytext(dl, false, 9.0f, ImVec2(b.x - 3 - ks.x, b.y - 2 - ks.y), with_alpha(ic, 0.8f), key, false);
            if (hv) tooltip(a, b, TipSide::Right, tools[i].tip, key);
        }
        y += 3 * (th + 4.0f) + 6.0f;
        ytext(dl, true, 11.0f, ImVec2(x0 + 2, y), y2k::label, "Shape");
        y += 18;
        // The shapes, then the "+" (add from a file), one row.
        const int tiles = InputState::kInsertShapes + 1;
        const float sw = (w - 4.0f * (float)(tiles - 1)) / (float)tiles;
        for (int i = 0; i < tiles; i++) {
            ImVec2 a(x0 + i * (sw + 4.0f), y), b(a.x + sw, a.y + 36);
            bool hv, held;
            char id[16]; std::snprintf(id, sizeof id, "##ySh%d", i);
            const bool plus = i == tiles - 1;
            if (hit(id, a, ImVec2(sw, 36), &hv, &held)) {
                if (plus) in.import_force_append = true;
                else { in.insert_part = i; in.interaction_mode = IM::INSERT; }
            }
            const bool on = !plus && in.insert_part == i;
            gloss_tile(dl, a, b, 4.0f, on, hv, held);
            ImU32 col = on ? y2k::on_text : y2k::text;
            ImVec2 c((a.x + b.x) * 0.5f, a.y + 18);
            if (plus) {
                dl->AddLine(ImVec2(c.x - 6, c.y), ImVec2(c.x + 6, c.y), col, 1.75f);
                dl->AddLine(ImVec2(c.x, c.y - 6), ImVec2(c.x, c.y + 6), col, 1.75f);
            } else {
                draw_icon(dl, kShapeIcon[i], c, 22.0f, col);
            }
            if (hv) tooltip(a, b, TipSide::Right, plus ? "Add a mesh from a file" : kShapeName[i], nullptr);
        }
        y += 44;
    } else {
        ytext(dl, true, 11.0f, ImVec2(x0 + 2, y), y2k::label, in.paint_mode ? "Paint Tools" : "Brushes");
        y += 18;
        for (int i = 0; i < count; i++) {
            const RailBrush& br = brushes[i];
            const char* key = key_of(br);
            ImVec2 a(x0 + (i % 2) * (tw + 4.0f), y + (i / 2) * (th + 4.0f)), b(a.x + tw, a.y + th);
            bool hv, held;
            char id[16]; std::snprintf(id, sizeof id, "##yb%d", i);
            bool clicked = hit(id, a, ImVec2(tw, th), &hv, &held);
            bool on = editing && rail_brush_on(in, br, smooth_on);
            gloss_tile(dl, a, b, 5.0f, on, hv, held);
            ImU32 ic = on ? y2k::on_text : IM_COL32(0xEC, 0xEC, 0xEC, 255);
            draw_icon(dl, br.icon, ImVec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f - 1), 22.0f, ic);
            ImVec2 ks = ysize(false, 9.0f, key);
            ytext(dl, false, 9.0f, ImVec2(b.x - 3 - ks.x, b.y - 2 - ks.y), with_alpha(ic, 0.8f), key, false);
            if (hv) tooltip(a, b, TipSide::Right, br.name,
                            br.type == BrushType::SMOOTH ? "Shift Shift" : key);
            if (clicked) {
                if (br.type == BrushType::SMOOTH) {
                    if (!in.smooth_locked) { in.smooth_locked = true; in.sync_live_settings(); }
                    else in.clear_smooth_lock();
                } else {
                    rail_pick(in, br);
                }
            }
        }
        y += ((count + 1) / 2) * (th + 4.0f) + 6.0f;
    }

    // Alpha. The bucket and the picker have no stamp.
    const bool alpha_brush = brush_uses_alpha(current) &&
                             !(current == BrushType::PAINT &&
                               (in.bucket_active || in.color_pick_active ||
                                in.paint_blend_active));   // Blend smears, no stamp
    if (editing && !smooth_on && alpha_brush && lib && lib->count() > 0) {
        ytext(dl, true, 11.0f, ImVec2(x0 + 2, y), y2k::label, "Alpha");
        y += 18;
        ImVec2 a(x0, y), b(x0 + w, y + 72);
        bool hv, held;
        if (hit("##yAlpha", a, ImVec2(w, 72), &hv, &held)) ImGui::OpenPopup("##alphapick");
        inset(dl, a, b, 6.0f);
        dl->AddRect(a, b, y2k::edge, 6.0f);
        int ai = std::max(0, std::min(in.active_alpha, lib->count() - 1));
        const AlphaEntry& ae = lib->get(ai);
        draw_alpha_preview(dl, ImVec2((a.x + b.x) * 0.5f - 26, a.y + 10), 52.0f, ae.preview, false,
                           ae.is_decal() ? ae.preview_rgb : nullptr);
        if (hv) tooltip(a, b, TipSide::Right, ae.name.c_str(), nullptr);
        alpha_picker_popup(in, lib, ImVec2(kLeftW + 6.0f, y - 8.0f));
        y += 72 + 10;
    }
    // The bucket's pattern, in the same well, then a tiling pattern's size and turn.
    if (editing && !smooth_on && current == BrushType::PAINT && in.bucket_active) {
        const AlphaLibrary& pl = fill_patterns();
        ytext(dl, true, 11.0f, ImVec2(x0 + 2, y), y2k::label, "Pattern");
        y += 18;
        ImVec2 a(x0, y), b(x0 + w, y + 72);
        bool hv, held;
        if (hit("##yPattern", a, ImVec2(w, 72), &hv, &held)) ImGui::OpenPopup("##patternpick");
        inset(dl, a, b, 6.0f);
        dl->AddRect(a, b, y2k::edge, 6.0f);
        const int pi = std::max(0, std::min(in.fill_pattern, pl.count() - 1));
        draw_alpha_preview(dl, ImVec2((a.x + b.x) * 0.5f - 26, a.y + 10), 52.0f, pl.get(pi).preview);
        if (hv) tooltip(a, b, TipSide::Right, pl.get(pi).name.c_str(), nullptr);
        pattern_picker_popup(in, ImVec2(kLeftW + 6.0f, y - 8.0f));
        y += 72 + 10;
        if (pi != kFillSolid && pi != kFillGradient) {
            char v[16];
            float t;
            ytext(dl, true, 11.0f, ImVec2(x0 + 2, y), y2k::label, "Rotate");
            std::snprintf(v, sizeof v, "%.0f\xC2\xB0", in.fill_angle);
            ytext(dl, true, 11.0f, ImVec2(x0 + w - ysize(true, 11.0f, v).x, y), y2k::value, v);
            y += 17;
            t = y2k_track("##yFillAngle", dl, ImVec2(x0, y), w, 14.0f, in.fill_angle / 180.0f,
                          "Pattern rotation");
            if (t >= 0.0f) in.fill_angle = 180.0f * std::max(0.0f, std::min(1.0f, t));
            y += 24;
        }
        {   // Stop at paint: paint unlike the clicked colour walls the fill, like the mask.
            bool hv, held;
            ImVec2 ls = ysize(true, 11.0f, "Stop at paint");
            if (hit("##yPaintWalls", ImVec2(x0, y), ImVec2(w, 20), &hv, &held))
                in.bucket_paint_walls = !in.bucket_paint_walls;
            ImVec2 a(x0 + 2, y + 3), b(x0 + 16, y + 17);
            inset(dl, a, b, 2.0f);
            if (in.bucket_paint_walls) {
                dl->AddLine(ImVec2(a.x + 3, a.y + 7), ImVec2(a.x + 6, a.y + 10), y2k::orange, 2.0f);
                dl->AddLine(ImVec2(a.x + 6, a.y + 10), ImVec2(a.x + 11, a.y + 3), y2k::orange, 2.0f);
            }
            ytext(dl, true, 11.0f, ImVec2(x0 + 22, y + 10 - ls.y * 0.5f), hv ? IM_COL32_WHITE : y2k::text, "Stop at paint");
            y += 26;
        }
    }

    // Tool options.
    const bool paint_on = editing && current == BrushType::PAINT && !smooth_on;
    if (paint_on) {
        ytext(dl, true, 11.0f, ImVec2(x0 + 2, y), y2k::label, "Paint");
        y += 18;
        const float hw = (w - 4.0f) * 0.5f;
        bool hv, held;
        ImVec2 a(x0, y);
        if (hit("##yPc", a, ImVec2(hw, 22), &hv, &held)) in.paint_target_density = false;
        gloss_tile(dl, a, ImVec2(a.x + hw, a.y + 22), 3.0f, !in.paint_target_density, hv, held);
        ImVec2 s1 = ysize(true, 10.0f, "Colour");
        ytext(dl, true, 10.0f, ImVec2(a.x + (hw - s1.x) * 0.5f, a.y + 5), !in.paint_target_density ? y2k::on_text : y2k::text,
              "Colour", in.paint_target_density);
        a = ImVec2(x0 + hw + 4, y);
        if (hit("##yPd", a, ImVec2(hw, 22), &hv, &held)) { in.paint_target_density = true; in.color_pick_active = false; in.bucket_active = false; }
        gloss_tile(dl, a, ImVec2(a.x + hw, a.y + 22), 3.0f, in.paint_target_density, hv, held);
        ImVec2 s2 = ysize(true, 10.0f, "Density");
        ytext(dl, true, 10.0f, ImVec2(a.x + (hw - s2.x) * 0.5f, a.y + 5), in.paint_target_density ? y2k::on_text : y2k::text,
              "Density", !in.paint_target_density);
        y += 30;
        ImGui::SetCursorScreenPos(ImVec2(x0, y));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 4));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, 6));
        if (!in.paint_target_density) {
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(13, 13));
            ImGui::ColorEdit3("##ypaintA", in.paint_color, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
            ImGui::SameLine();
            ImGui::ColorEdit3("##ypaintB", in.paint_color_alt, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
            ImGui::PopStyleVar();
            y += 34;
            ytext(dl, false, 10.0f, ImVec2(x0, y),
                  in.color_pick_active || in.bucket_active ? y2k::amber : y2k::muted,
                  in.color_pick_active ? "Picking..." : in.bucket_active ? "Click to fill, Ctrl erases"
                                                                         : "Q/E swap  C pick", false);
        } else {
            ImGui::PushFont(nullptr, 10.0f);
            ImGui::SetNextItemWidth(w);
            ImGui::SliderFloat("##ydC", &in.density_coarse_mult, 1.0f, 4.0f, "green x%.2f");
            if (ImGui::IsItemHovered()) ui_set_tip("Remesh edge length where painted green (coarse)");
            ImGui::SetNextItemWidth(w);
            ImGui::SliderFloat("##ydF", &in.density_fine_mult, 0.2f, 1.0f, "red x%.2f");
            if (ImGui::IsItemHovered()) ui_set_tip("Remesh edge length where painted red (dense)");
            ImGui::PopFont();
        }
        ImGui::PopStyleVar(2);
    }
    if (mode == InputState::InteractionMode::INSERT) {
        ytext(dl, false, 10.0f, ImVec2(x0, y), y2k::muted, "Click: place. Drag:", false);
        ytext(dl, false, 10.0f, ImVec2(x0, y + 13), y2k::muted, "size and turn.", false);
        ytext(dl, false, 10.0f, ImVec2(x0, y + 26), y2k::muted, "Q / E: the shape.", false);
        ytext(dl, false, 10.0f, ImVec2(x0, y + 39), y2k::muted, "Esc: back to Select.", false);
    }
    if (mode == InputState::InteractionMode::SELECT) {
        static const char* lines[4][4] = {
            {"Click to pick,", "drag to move,", "right-drag to scale.", "Q / E rotate."},
            {"Drag an arm: along it,", "a corner: across two,", "the centre ring: in view.", ""},
            {"Drag an arm: one axis,", "a corner: two,", "the centre ring: all.", ""},
            {"Drag a ring to turn", "about its axis.", "Shift: 5 degree steps.", "Q / E: about the view."},
        };
        const int t = (int)in.object_tool;
        for (int i = 0; i < 4; i++)
            ytext(dl, false, 10.0f, ImVec2(x0, y + 13.0f * i), y2k::muted, lines[t][i], false);
    }
    end_shelf();
}

void y2k_right(InputState& in, int W, int H, MultiresInfo mres) {
    const float h = (float)H - kTopH - kBotH, x = (float)W - kRightW;
    if (!begin_shelf("##yRight", ImVec2(x, kTopH), ImVec2(kRightW, h))) { end_shelf(); return; }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    hgrad(dl, ImVec2(x, kTopH), ImVec2(x + kRightW, kTopH + h), IM_COL32(0x3B, 0x3B, 0x3F, 255), IM_COL32(0x4A, 0x4A, 0x4E, 255));
    dl->AddLine(ImVec2(x + 0.5f, kTopH), ImVec2(x + 0.5f, kTopH + h), y2k::edge);
    dl->AddLine(ImVec2(x + kRightW - 0.5f, kTopH), ImVec2(x + kRightW - 0.5f, kTopH + h), IM_COL32(255, 255, 255, 31));

    struct C { const char* id; const char* name; const char* tip; const char* key; Icon icon; bool sep; };
    const C cmds[] = {
        {"##yUndo", "Undo", "Undo", in.key_label(KeyAction::UNDO), Icon::CmdUndo, false},
        {"##yRedo", "Redo", "Redo", in.key_label(KeyAction::REDO), Icon::CmdRedo, false},
        {"##yUp",   "Divide", "Subdivision up", in.key_label(KeyAction::LEVEL_UP), Icon::CmdLevelUp, true},
        {"##yDn",   "Lower", "Subdivision down", in.key_label(KeyAction::LEVEL_DOWN), Icon::CmdLevelDown, false},
        {"##yMrg",  "Merge", "SDF merge", in.key_label(KeyAction::MERGE), Icon::CmdMerge, false},
        {"##yMir",  "Mirror X", "Mirror X", nullptr, Icon::ViewMirrorX, true},
        {"##yVis",  "Paint", in.paint_visible ? "Paint shown while sculpting" : "Paint hidden while sculpting",
                    nullptr, in.paint_visible ? Icon::ViewPaintShow : Icon::ViewPaintHide, false},
        {"##ySave", "Save", kSaveTip, in.key_label(KeyAction::SAVE), Icon::CmdSave, true},
        {"##ySavI", "Save +", "Save numbered copy", nullptr, Icon::CmdSaveCopy, false},
        {"##yOpen", "Open", "Open", in.key_label(KeyAction::OPEN), Icon::CmdOpen, false},
        {"##yExp",  "Export", "Export", in.key_label(KeyAction::EXPORT), Icon::CmdExport, false},
        {"##yKeys", "Keys", "Shortcuts", nullptr, Icon::UiShortcuts, true},
        {"##yMenu", "Menu", "Menu", nullptr, Icon::UiMenu, false},
#ifdef __EMSCRIPTEN__
        // Last rather than before Menu: the switch below and menu_y key on indices.
        {"##yFull", "Full", in.is_fullscreen ? "Exit fullscreen" : "Fullscreen",
                    in.key_label(KeyAction::FULLSCREEN),
                    in.is_fullscreen ? Icon::UiFullscreenExit : Icon::UiFullscreen, false},
#endif
    };
    const int n = (int)(sizeof cmds / sizeof cmds[0]);
    int nsep = 0;
    for (const C& c : cmds) nsep += c.sep ? 1 : 0;
    const float bh = std::max(30.0f, std::min(48.0f, (h - 20.0f - nsep * 14.0f) / n - 4.0f));
    const float bx = x + 8.0f, bw = kRightW - 16.0f;
    float y = kTopH + 10.0f, menu_y = y;
    for (int i = 0; i < n; i++) {
        const C& c = cmds[i];
        if (c.sep) {
            dl->AddLine(ImVec2(bx + 4, y + 5.5f), ImVec2(bx + bw - 4, y + 5.5f), y2k::well);
            dl->AddLine(ImVec2(bx + 4, y + 6.5f), ImVec2(bx + bw - 4, y + 6.5f), IM_COL32(255, 255, 255, 26));
            y += 14.0f;
        }
        bool enabled = (i == 2 || i == 3) ? in.mesh_locked : true;
        bool on = (i == 5 && in.mirror_x) || (i == 11 && ImGui::IsPopupOpen("##helppopup")) ||
                  (i == 12 && ImGui::IsPopupOpen("##burgermenu"));
        bool hv, held;
        ImVec2 a(bx, y), b(bx + bw, y + bh);
        bool clicked = hit(c.id, a, ImVec2(bw, bh), &hv, &held, enabled);
        gloss_tile(dl, a, b, 5.0f, on, hv && enabled, held);
        ImU32 col = on ? y2k::on_text : (enabled ? IM_COL32(0xEC, 0xEC, 0xEC, 255) : IM_COL32(0x80, 0x80, 0x84, 255));
        const float ip = bh >= 40.0f ? 20.0f : 16.0f;
        ImVec2 ns = ysize(true, 10.0f, c.name);
        float stack = ip + 3.0f + ns.y;
        draw_icon(dl, c.icon, ImVec2((a.x + b.x) * 0.5f, a.y + (bh - stack) * 0.5f + ip * 0.5f), ip, col);
        ytext(dl, true, 10.0f, ImVec2((a.x + b.x - ns.x) * 0.5f, a.y + (bh - stack) * 0.5f + ip + 3.0f), col, c.name, !on);
        if (hv) tooltip(a, b, TipSide::Left, c.tip, c.key);
        if (i == 12) menu_y = y;
        if (clicked) {
            switch (i) {
                case 0: in.undo_requested = true; break;
                case 1: in.redo_requested = true; break;
                case 2: in.level_switch_delta = +1; break;
                case 3: in.level_switch_delta = -1; break;
                case 4: in.voxel_merge_confirm_pending = true; break;
                case 5: in.mirror_x = !in.mirror_x; break;
                case 6: in.paint_visible = !in.paint_visible; break;
                case 7: (save_as_held(in) ? in.save_as_requested : in.save_requested) = true; break;
                case 8: in.save_incremental_requested = true; break;
                case 9: in.import_dialog_active = true; break;
                case 10: in.export_dialog_active = true; break;
                case 11: ImGui::OpenPopup("##helppopup"); break;
                case 12: ImGui::OpenPopup("##burgermenu"); break;
                case 13: in.fullscreen_toggle_requested = true; break;
            }
        }
        y += bh + 4.0f;
    }
    (void)mres;
    if (!in.help_seen && !in.debug_instance) { in.help_seen = true; ImGui::OpenPopup("##helppopup"); }

    static bool prev_menu_open = false;
    bool menu_open = ImGui::IsPopupOpen("##burgermenu");
    bool sync_tabs = menu_open && !prev_menu_open;
    prev_menu_open = menu_open;
    in.settings_menu_open = menu_open;
    // The menu opens out of the shelf to the left, bottom-aligned with the button.
    ImGui::SetNextWindowPos(ImVec2(x - 6.0f, menu_y + bh), ImGuiCond_Always, ImVec2(1, 1));
    ImGui::SetNextWindowSizeConstraints(ImVec2(300, 0), ImVec2(FLT_MAX, (float)H - kBotH - 16.0f));
    if (begin_skin_popup("##burgermenu", ImVec2(12, 12))) {
        draw_settings_menu_items(in, mres, sync_tabs);
        end_skin_popup();
    }
    draw_help_popup(in, W, H);
    end_shelf();
}

void y2k_bottom(const InputState& in, int W, int H, MultiresInfo mres, const SkinStats& st) {
    const float y0 = (float)H - kBotH;
    if (!begin_shelf("##yBottom", ImVec2(0, y0), ImVec2((float)W, kBotH))) { end_shelf(); return; }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    vgrad(dl, ImVec2(0, y0), ImVec2((float)W, (float)H), IM_COL32(0x3A, 0x3A, 0x3E, 255), IM_COL32(0x2A, 0x2A, 0x2D, 255));
    dl->AddLine(ImVec2(0, y0 + 0.5f), ImVec2((float)W, y0 + 0.5f), y2k::edge);
    dl->AddLine(ImVec2(0, y0 + 1.5f), ImVec2((float)W, y0 + 1.5f), IM_COL32(255, 255, 255, 26));
    const float cy = y0 + kBotH * 0.5f;
    float x = 10.0f;
    auto seg = [&](const char* label, const char* value, ImU32 vcol, const char* tail, bool sep_after) {
        x += 12.0f;
        ImVec2 ls = ysize(false, 11.0f, label);
        ytext(dl, false, 11.0f, ImVec2(x, cy - ls.y * 0.5f), y2k::text, label);
        x += ls.x + 4.0f;
        ImVec2 vs = ysize(true, 11.0f, value);
        ytext(dl, true, 11.0f, ImVec2(x, cy - vs.y * 0.5f), vcol, value);
        x += vs.x;
        if (tail) {
            ImVec2 ts = ysize(false, 11.0f, tail);
            ytext(dl, false, 11.0f, ImVec2(x + 4.0f, cy - ts.y * 0.5f), y2k::text, tail);
            x += 4.0f + ts.x;
        }
        x += 12.0f;
        if (sep_after) dl->AddLine(ImVec2(x + 0.5f, cy - 7), ImVec2(x + 0.5f, cy + 7), IM_COL32(0x55, 0x55, 0x55, 255));
    };
    char tris[24], verts[24], lvl[12], of[16];
    fmt_thousands(tris, sizeof tris, st.tris);
    fmt_thousands(verts, sizeof verts, st.verts);
    std::snprintf(lvl, sizeof lvl, "%d", st.level);
    if (mres.locked) std::snprintf(of, sizeof of, "of %d", mres.lmax); else of[0] = '\0';
    seg("Tris", tris, y2k::text, nullptr, true);
    seg("Verts", verts, y2k::text, nullptr, true);
    seg("Level", lvl, y2k::text, of[0] ? of : nullptr, true);
    seg("Mirror", !in.mirror_x ? "Off" : in.mirror_topological ? "Topological" : "World",
        in.mirror_x ? y2k::amber : y2k::muted, nullptr, true);
    seg("Normals", in.fast_normals ? "Fast" : "Interpolated", y2k::text, nullptr, false);
    if (in.show_fps) {
        char f[16]; std::snprintf(f, sizeof f, "%.0f fps", st.fps);
        ImVec2 fs = ysize(false, 11.0f, f);
        ytext(dl, false, 11.0f, ImVec2((float)W - 22.0f - fs.x, cy - fs.y * 0.5f), y2k::muted, f);
    }
    end_shelf();
}

// The viewport sits sunk into the shelves: dark rim, inner top shadow, a lit lip below.
void y2k_bevel(int W, int H) {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImVec2 a(kLeftW, kTopH), b((float)W - kRightW, (float)H - kBotH);
    dl->AddRectFilledMultiColor(a, ImVec2(b.x, a.y + 8), IM_COL32(0, 0, 0, 140), IM_COL32(0, 0, 0, 140),
                                IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));
    dl->AddRectFilledMultiColor(a, ImVec2(a.x + 5, b.y), IM_COL32(0, 0, 0, 90), IM_COL32(0, 0, 0, 0),
                                IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 90));
    dl->AddRect(ImVec2(a.x - 0.5f, a.y - 0.5f), ImVec2(b.x + 0.5f, b.y + 0.5f), IM_COL32(0x12, 0x12, 0x14, 255));
    dl->AddLine(ImVec2(a.x, b.y - 0.5f), ImVec2(b.x, b.y - 0.5f), IM_COL32(255, 255, 255, 20));
}

void draw_y2k_ui(InputState& input, int W, int H, const AlphaLibrary* lib, MultiresInfo mres,
                 const SkinStats& st) {
    y2k_bevel(W, H);
    y2k_top(input, W, st);
    y2k_left(input, H, lib);
    y2k_right(input, W, H, mres);
    y2k_bottom(input, W, H, mres, st);
}

void viewfinder(int win_w, int win_h) {
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    const float ix = std::floor(win_w * 0.2625f) + 0.5f, iy = std::floor(win_h * 0.12f) + 0.5f;
    const float L = 24.0f, th = 1.5f;
    const ImU32 c = IM_COL32(236, 234, 242, 77);
    const float x0 = ix, x1 = win_w - ix, y0 = iy, y1 = win_h - iy;
    dl->AddLine(ImVec2(x0, y0), ImVec2(x0 + L, y0), c, th); dl->AddLine(ImVec2(x0, y0), ImVec2(x0, y0 + L), c, th);
    dl->AddLine(ImVec2(x1, y0), ImVec2(x1 - L, y0), c, th); dl->AddLine(ImVec2(x1, y0), ImVec2(x1, y0 + L), c, th);
    dl->AddLine(ImVec2(x0, y1), ImVec2(x0 + L, y1), c, th); dl->AddLine(ImVec2(x0, y1), ImVec2(x0, y1 - L), c, th);
    dl->AddLine(ImVec2(x1, y1), ImVec2(x1 - L, y1), c, th); dl->AddLine(ImVec2(x1, y1), ImVec2(x1, y1 - L), c, th);
}

} // namespace

// ============================================================================

namespace {
// ImGui sizes a font by its line box (hhea ascender - descender); CSS, and so the
// handoff's specs, size it by the em. For Plex that box is 1.3 em, so "14 px" in
// ImGui came out like 11 px on the boards. Read the ratio from the font's own
// tables and hand it to ExtraSizeScale, so every size in this file means em px.
float em_correction(const unsigned char* ttf, int size) {
    auto u16 = [&](int o) { return (o + 2 <= size) ? (int)((ttf[o] << 8) | ttf[o + 1]) : 0; };
    auto s16 = [&](int o) { int v = u16(o); return v >= 0x8000 ? v - 0x10000 : v; };
    auto u32 = [&](int o) {
        return (o + 4 <= size) ? (int)(((unsigned)ttf[o] << 24) | (ttf[o + 1] << 16) |
                                       (ttf[o + 2] << 8) | ttf[o + 3]) : 0;
    };
    int head = 0, hhea = 0, n = u16(4);
    for (int i = 0; i < n; i++) {
        int rec = 12 + i * 16;
        if (std::memcmp(ttf + rec, "head", 4) == 0) head = u32(rec + 8);
        if (std::memcmp(ttf + rec, "hhea", 4) == 0) hhea = u32(rec + 8);
    }
    if (!head || !hhea) return 1.0f;
    int upem = u16(head + 18);
    int box = s16(hhea + 4) - s16(hhea + 6);
    return (upem > 0 && box > 0) ? (float)box / (float)upem : 1.0f;
}

} // namespace

void ui_skin_load_fonts() {
    ImGuiIO& io = ImGui::GetIO();
    // ProggyClean first, explicitly: it is what the classic skin always rendered
    // with (ImGui picks the bitmap default at the old 13 px size).
    g_classic_font = io.Fonts->AddFontDefaultBitmap();
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;      // static arrays from ui_fonts_generated.h
    cfg.OversampleH = 2;
    auto add = [&](const unsigned char* data, int size, const char* name) {
        std::snprintf(cfg.Name, sizeof cfg.Name, "%s", name);
        cfg.ExtraSizeScale = em_correction(data, size);
        return io.Fonts->AddFontFromMemoryTTF((void*)data, size, 14.0f, &cfg);
    };
    g_fonts[(int)UiFont::Sans]         = add(k_font_IBMPlexSans_Regular,  k_font_IBMPlexSans_Regular_size,  "IBM Plex Sans");
    g_fonts[(int)UiFont::SansSemibold] = add(k_font_IBMPlexSans_SemiBold, k_font_IBMPlexSans_SemiBold_size, "IBM Plex Sans SemiBold");
    g_fonts[(int)UiFont::Mono]         = add(k_font_IBMPlexMono_Regular,  k_font_IBMPlexMono_Regular_size,  "IBM Plex Mono");
    g_fonts[(int)UiFont::MonoMedium]   = add(k_font_IBMPlexMono_Medium,   k_font_IBMPlexMono_Medium_size,   "IBM Plex Mono Medium");

    // DOS: the HUD's own 8x8 font (ChiselBitmap.ttf, built from text_overlay.cpp's
    // font_data[]), unhinted pixels kept hard. It only covers ASCII 32-122, so Plex
    // Mono is merged in underneath for anything else (braces, tilde, accents, the
    // degree sign in the FOV slider).
    ImFontConfig bc;
    bc.FontDataOwnedByAtlas = false;
    bc.OversampleH = bc.OversampleV = 1;
    bc.PixelSnapH = true;
    std::snprintf(bc.Name, sizeof bc.Name, "Chisel Bitmap");
    bc.ExtraSizeScale = em_correction(k_font_ChiselBitmap, k_font_ChiselBitmap_size);
    g_bitmap_font = io.Fonts->AddFontFromMemoryTTF((void*)k_font_ChiselBitmap, k_font_ChiselBitmap_size,
                                                   16.0f, &bc);
    ImFontConfig mc = cfg;
    mc.MergeMode = true;
    mc.ExtraSizeScale = em_correction(k_font_IBMPlexMono_Regular, k_font_IBMPlexMono_Regular_size);
    std::snprintf(mc.Name, sizeof mc.Name, "IBM Plex Mono (DOS fallback)");
    io.Fonts->AddFontFromMemoryTTF((void*)k_font_IBMPlexMono_Regular, k_font_IBMPlexMono_Regular_size,
                                   16.0f, &mc);
    // Y2K: Verdana is what board E calls for, but it is Microsoft's and can't ship
    // with Chisel, so it is borrowed from the OS when present. DejaVu Sans (a Vera
    // descendant, close in width and feel) is the usual Linux stand-in; failing both,
    // the skin falls back to Plex. Nothing found on the web build, by design.
    {
        std::string win;
        if (const char* wd = std::getenv("WINDIR")) win = std::string(wd) + "\\Fonts\\";
        const std::string reg[] = {
            win + "verdana.ttf",
            "/usr/share/fonts/truetype/msttcorefonts/Verdana.ttf",
            "/usr/share/fonts/TTF/verdana.ttf",
            "/System/Library/Fonts/Supplemental/Verdana.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/TTF/DejaVuSans.ttf",
            "/usr/share/fonts/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
        };
        const std::string bld[] = {
            win + "verdanab.ttf",
            "/usr/share/fonts/truetype/msttcorefonts/Verdana_Bold.ttf",
            "/usr/share/fonts/TTF/verdanab.ttf",
            "/System/Library/Fonts/Supplemental/Verdana Bold.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
            "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
            "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf",
            "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf",
        };
        auto load_first = [&](const std::string* paths, int n, const char* name) -> ImFont* {
            for (int i = 0; i < n; i++) {
                if (paths[i].empty() || paths[i][0] == '\\') continue;
                FILE* f = std::fopen(paths[i].c_str(), "rb");
                if (!f) continue;
                std::fseek(f, 0, SEEK_END);
                long sz = std::ftell(f);
                std::fseek(f, 0, SEEK_SET);
                if (sz <= 0 || sz > (32L << 20)) { std::fclose(f); continue; }
                unsigned char* buf = (unsigned char*)IM_ALLOC((size_t)sz);   // atlas frees it
                size_t got = std::fread(buf, 1, (size_t)sz, f);
                std::fclose(f);
                if (got != (size_t)sz) { IM_FREE(buf); continue; }
                ImFontConfig yc;
                yc.OversampleH = 2;
                yc.ExtraSizeScale = em_correction(buf, (int)sz);
                std::snprintf(yc.Name, sizeof yc.Name, "%s", name);
                if (ImFont* font = io.Fonts->AddFontFromMemoryTTF(buf, (int)sz, 12.0f, &yc)) return font;
            }
            return nullptr;
        };
        g_y2k_font = load_first(reg, (int)(sizeof reg / sizeof reg[0]), "Y2K regular");
        g_y2k_bold = load_first(bld, (int)(sizeof bld / sizeof bld[0]), "Y2K bold");
        if (!g_y2k_font) g_y2k_font = g_fonts[(int)UiFont::Sans];
        if (!g_y2k_bold) g_y2k_bold = g_fonts[(int)UiFont::SansSemibold];
    }

}

// It never asks for a frame itself: a drawn frame repaints the whole scene. Asleep, main steps
// it over a kept picture. Where it can't (row_breathes off: another window has the focus), it
// settles at full colour inside main's 1 s idle tail.
void ui_skin_active_row(const InputState& input, ImDrawList* dl, ImVec2 a, ImVec2 b, float r) {
    const float dt = ImGui::GetIO().DeltaTime;
    Breath& g = g_breath;
    if (input.row_breathes || input.idle_for < 0.25f) g.amp = std::min(1.0f, g.amp + std::min(dt, 0.05f) / 0.3f);
    else                                              g.amp = std::max(0.0f, g.amp - dt / 0.5f);
    g.t = g.amp > 0.0f ? std::fmod(g.t + std::min(dt, 0.25f), kBreathRound) : 0.0f;
    g.dl = dl;
    g.col = breath_colour();
    g.v0 = dl->VtxBuffer.Size;
    dl->AddRect(a, b, g.col, rad(r), 0, 2.0f);
    g.v1 = dl->VtxBuffer.Size;
}

bool ui_skin_breath_shown() { return g_breath.dl && g_breath.v1 > g_breath.v0; }

bool ui_skin_breath_step(float dt, bool* changed, float* wait) {
    *changed = false; *wait = 0.0f;
    if (!ui_skin_breath_shown() || g_breath.v1 > g_breath.dl->VtxBuffer.Size) return false;
    g_breath.amp = 1.0f;
    g_breath.t = std::fmod(g_breath.t + dt, kBreathRound);
    const ImU32 col = breath_colour();
    if (col != g_breath.col) {
        // See-through vertices are the line's smooth edge: those stay so.
        for (int i = g_breath.v0; i < g_breath.v1; i++) {
            ImU32& v = g_breath.dl->VtxBuffer[i].col;
            if (v & IM_COL32_A_MASK) v = col;
        }
        g_breath.col = col;
        *changed = true;
    }
    if (g_breath.t < kBreathLit) *wait = kBreathLit - g_breath.t;
    return true;
}

void ui_skin_begin_frame(const InputState& input) {
    g_breath.dl = nullptr;   // the list says where it is, if one is up
    ImGuiIO& io = ImGui::GetIO();
    ImGuiStyle& s = ImGui::GetStyle();
    if (!g_style_ready) {
        g_classic_style = s; g_style_ready = true;
        g_active_skin = InputState::UiSkin::CLASSIC;    // what the context starts as
        set_theme(false);
    }
    InputState::UiSkin want = g_fonts[0] ? input.ui_skin : InputState::UiSkin::CLASSIC;
    if (want == InputState::UiSkin::DOS && !g_bitmap_font) want = InputState::UiSkin::MODERN;
    const int accent = std::max(0, std::min(kAccentCount - 1, input.ui_accent));
    if (accent != g_accent) {
        g_accent = accent;
        if (g_active_skin == InputState::UiSkin::MODERN && want == InputState::UiSkin::MODERN) {
            set_theme(false);
            apply_accent_style();
        }
    }
    if (want != g_active_skin) {
        // Keep the app's own non-colour tweaks (hover delays) across the swap.
        float hn = s.HoverDelayNormal, hs = s.HoverDelayShort;
        s = g_classic_style;
        switch (want) {
            case InputState::UiSkin::MODERN:
                apply_modern_style();
                io.FontDefault = g_fonts[(int)UiFont::Sans];
                s.FontSizeBase = 14.0f;
                break;
            case InputState::UiSkin::DOS:
                apply_dos_style();
                io.FontDefault = g_bitmap_font;
                s.FontSizeBase = 16.0f;
                break;
            case InputState::UiSkin::Y2K:
                apply_y2k_style();
                io.FontDefault = g_y2k_font;
                s.FontSizeBase = 12.0f;
                break;
            case InputState::UiSkin::CLASSIC:
                io.FontDefault = g_classic_font;
                s.FontSizeBase = 13.0f;
                break;
        }
        s.HoverDelayNormal = hn; s.HoverDelayShort = hs;
        set_theme(want == InputState::UiSkin::DOS, want == InputState::UiSkin::Y2K);
        g_active_skin = want;
    }
    g_mat = material_from(input);
    // Read at frame start, before any popup has pushed over it.
    g_theme_popup_bg = s.Colors[ImGuiCol_PopupBg];
}

ImFont* ui_skin_font(UiFont f) {
    return g_active_skin == InputState::UiSkin::CLASSIC ? nullptr : F(f);
}

float ui_skin_menu_item_width(float w) { return g_dos ? w * 2.2f : (g_y2k ? w * 1.2f : w); }

void ui_skin_backdrop_params(const InputState& input, float* blur_px, float* saturate) {
    float m = std::max(0.0f, std::min(1.0f, input.ui_material / 100.0f));
    *blur_px = input.ui_skin != InputState::UiSkin::MODERN ? 0.0f : 22.0f * (1.0f - m);
    if (*blur_px < 0.66f) *blur_px = 0.0f;
    *saturate = 1.0f + 0.5f * (1.0f - m);
}

void ui_skin_popup_background() {
    window_panel(16.0f);
}

// A few slots, not one: a frame can ask about two spots (a menu tip and the item
// under it), and a single slot would keep resetting itself and never show either.
bool ui_tip_due(ImVec2 key) {
    constexpr double kDelay = 0.45;   // rest this long before a note pops
    constexpr double kWarm  = 0.30;   // ...unless one was up this recently
    struct Slot { ImVec2 key; double t0; int frame; };
    static Slot slots[4] = {};
    static double last_shown = -1.0;
    const int frame = ImGui::GetFrameCount();
    const double now = ImGui::GetTime();
    Slot* s = nullptr;
    for (Slot& c : slots)
        if (c.frame >= frame - 1 && c.key.x == key.x && c.key.y == key.y) { s = &c; break; }
    if (!s) {   // a new spot: reuse the stalest slot
        s = &slots[0];
        for (Slot& c : slots) if (c.frame < s->frame) s = &c;
        const bool warm = last_shown >= 0.0 && now - last_shown < kWarm;
        *s = { key, warm ? now - kDelay : now, frame };
    }
    s->frame = frame;
    if (now - s->t0 < kDelay) return false;
    last_shown = now;
    return true;
}

void ui_set_tip(const char* fmt, ...) {
    if (!ui_tip_due(ImGui::GetItemRectMin())) return;
    va_list args;
    va_start(args, fmt);
    ImGui::SetTooltipV(fmt, args);
    va_end(args);
}

void ui_skin_menu_tip(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    if (g_active_skin == InputState::UiSkin::CLASSIC) {
        if (ui_tip_due(ImGui::GetItemRectMin())) ImGui::SetTooltipV(fmt, args);
        va_end(args);
        return;
    }
    static char buf[1024];
    std::vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    // Anchored on the menu's left edge at the item's height: every skin docks the
    // menu on the right, so the chip sits beside it like the dock's sit beside the rail.
    const float left = ImGui::GetWindowPos().x;
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    tooltip(ImVec2(left, a.y), ImVec2(left, b.y), TipSide::Left, buf, nullptr, true);
}

void ui_skin_push_dropdown_bg() {
    ImVec4 c = g_theme_popup_bg;
    c.w = 1.0f;
    ImGui::PushStyleColor(ImGuiCol_PopupBg, c);
}

// Viewfinder corners and, under it, the line width of the marks it puts round each mesh
// in UV mode (outline + brackets). Shown in the DOS and Modern menus.
static void viewfinder_menu_rows(InputState& input, float w) {
    ImGui::Checkbox("Viewfinder corners", &input.ui_viewfinder);
    if (ImGui::IsItemHovered())
        ui_skin_menu_tip("Corners round the view, and in UV mode brackets and an\n"
                         "outline round each mesh, in its islands' colour.");
    ImGui::BeginDisabled(!input.ui_viewfinder);
    ImGui::SetNextItemWidth(w);
    ImGui::SliderFloat("##uiViewfinderPx", &input.ui_viewfinder_px, 0.5f, 6.0f, "line %.1f px");
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ui_skin_menu_tip("How thick the UV mode outline and brackets are drawn.");
}

void draw_appearance_menu_items(InputState& input) {
    ImFont* semi = ui_skin_font(UiFont::SansSemibold);
    if (semi) ImGui::PushFont(semi, (g_dos || g_y2k) ? 0.0f : 11.0f);
    if (g_dos)      ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.333f, 1.0f), "APPEARANCE");
    else if (g_y2k) ImGui::TextColored(ImVec4(1.0f, 0.70f, 0.28f, 1.0f), "Appearance");
    else            ImGui::TextDisabled("APPEARANCE");
    if (semi) ImGui::PopFont();

    int skin = (int)input.ui_skin;
    ImGui::RadioButton("Modern", &skin, (int)InputState::UiSkin::MODERN);
    ImGui::SameLine();
    ImGui::RadioButton("DOS", &skin, (int)InputState::UiSkin::DOS);
    if (ImGui::IsItemHovered())
        ui_skin_menu_tip("Chisel Weasel's own 8x8 font, the CGA palette and pixel icons.");
    ImGui::SameLine();
    ImGui::RadioButton("2000s", &skin, (int)InputState::UiSkin::Y2K);
    if (ImGui::IsItemHovered())
        ui_skin_menu_tip("Early-2000s 3D app: docked shelves, glossy tiles, orange.");
    ImGui::SameLine();
    ImGui::RadioButton("Classic", &skin, (int)InputState::UiSkin::CLASSIC);
    if (ImGui::IsItemHovered())
        ui_skin_menu_tip("The original button islands and bitmap-font HUD.");
    input.ui_skin = (InputState::UiSkin)skin;
#ifdef __EMSCRIPTEN__
    // UI scale: the whole page, touch screens only (desktop has the browser's zoom and
    // a mouse). Greyed out until a finger has been seen. The slider shows the pending
    // value while dragged and applies on release: rescaling the page under the finger
    // mid-drag would move the slider out from under it.
    {
        static int pending = 100;
        static bool dragging = false;
        if (!dragging) pending = input.ui_scale_touch;
        ImGui::BeginDisabled(!input.touch_mode);
        ImGui::SetNextItemWidth(160.0f);
        ImGui::SliderInt("UI scale##uiScale", &pending, 40, 150, "%d%%");
        dragging = ImGui::IsItemActive();
        if (ImGui::IsItemDeactivatedAfterEdit())
            input.ui_scale_touch = (pending + 2) / 5 * 5;   // snap to 5 %
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ui_skin_menu_tip(input.touch_mode
                ? "Size of everything on screen, applied when you let go.\n"
                  "Smaller gives the model more room and sharper pixels."
                : "Touch screens only: tap the screen to use it.");
    }
#endif
    if (input.ui_skin == InputState::UiSkin::DOS)
        viewfinder_menu_rows(input, 268.0f);
    if (input.ui_skin != InputState::UiSkin::MODERN) return;

    const float w = 268.0f;
    {   // Button colour: the swatches in a row, round the wheel, the picked one ringed.
        ImGui::TextUnformatted("Button colour");
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float sw = 26.0f, gap = (w - kAccentCount * sw) / (kAccentCount - 1);
        for (int j = 0; j < kAccentCount; j++) {
            const int i = kAccentOrder[j];
            if (j) ImGui::SameLine(0.0f, gap);
            ImGui::PushID(i);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##accent", ImVec2(sw, sw))) input.ui_accent = i;
            const bool hov = ImGui::IsItemHovered();
            const Accent& a = kAccents[i];
            dl->AddRectFilled(p, ImVec2(p.x + sw, p.y + sw), IM_COL32(a.r, a.g, a.b, 255), 7.0f);
            if (i == input.ui_accent)
                dl->AddRect(ImVec2(p.x - 3, p.y - 3), ImVec2(p.x + sw + 3, p.y + sw + 3), IM_COL32(255, 255, 255, 230), 9.0f, 0, 2.0f);
            else if (hov)
                dl->AddRect(ImVec2(p.x - 2, p.y - 2), ImVec2(p.x + sw + 2, p.y + sw + 2), IM_COL32(255, 255, 255, 90), 8.0f, 0, 1.0f);
            if (hov) ui_skin_menu_tip("%s", a.name);
            ImGui::PopID();
        }
    }
    const float m = input.ui_material;
    const char* mname = m < 20.0f ? "Clear" : (m < 75.0f ? "Tinted" : "Solid");
    ImGui::TextUnformatted("Panel material");
    ImGui::SameLine(w - ImGui::CalcTextSize(mname).x + ImGui::GetStyle().WindowPadding.x * 0.0f);
    ImFont* mono = ui_skin_font(UiFont::Mono);
    if (mono) ImGui::PushFont(mono, 0.0f);
    ImGui::TextColored(ImVec4(0xC9 / 255.0f, 0xC6 / 255.0f, 0xD4 / 255.0f, 1.0f), "%s", mname);
    if (mono) ImGui::PopFont();
    ImGui::SetNextItemWidth(w);
    ImGui::SliderFloat("##uiMaterial", &input.ui_material, 0.0f, 100.0f, "%.0f");
    if (ImGui::IsItemHovered())
        ui_skin_menu_tip("Clear glass blurs the model behind the panels (one extra\n"
                         "GPU pass per frame); Solid turns the blur off entirely.");
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(w, 12.0f));
        const float fs = 11.0f;
        ImVec2 t = text_size(UiFont::Sans, fs, "Tinted"), s = text_size(UiFont::Sans, fs, "Solid");
        text_at(dl, UiFont::Sans, fs, ImVec2(p.x, p.y - 4.0f), kMuted, "Clear glass");
        text_at(dl, UiFont::Sans, fs, ImVec2(p.x + (w - t.x) * 0.5f, p.y - 4.0f), kMuted, "Tinted");
        text_at(dl, UiFont::Sans, fs, ImVec2(p.x + w - s.x, p.y - 4.0f), kMuted, "Solid");
    }
    viewfinder_menu_rows(input, w);
    ImGui::Checkbox("Springy motion", &input.ui_motion);
}

// Touch mode: the on-screen Ctrl and Shift (shell.html, real DOM over the canvas) flank
// the model — Ctrl on the left edge, Shift on the right — side by side at one height,
// just above the bottom docks (the higher of the brush panel's rest top and the status
// panel's top). As big as kModsPx when there's room, shrinking rather than climbing
// into the brush button. Hidden while a dock is grown or a popup is open (the strip,
// the menu): DOM sits above the canvas and would cover them.
void place_touch_mods(const InputState& input, int win_w, int win_h) {
    if (!input.touch_mode) { g_any_dock_big = false; return; }
    const float bottom = std::min(g_brush_top, g_status_top > 0.0f ? g_status_top : g_brush_top) - 14.0f;
    const float room = bottom - (g_rail_bottom + 14.0f);
    float top;
    if (room >= 52.0f) {
        g_mods_px = std::floor(std::min(kModsPx, room));
        top = bottom - g_mods_px;
    } else {
        // No room above the docks (a short screen at a big UI scale: the brush panel
        // sits beside the rail, reaching up past the brush button's bottom). Drop to
        // just under the brush button instead, in the strip between the screen edge
        // and the brush panel, sized to fit there.
        top = g_rail_bottom + 14.0f;
        const float w = g_brush_left > kEdge ? g_brush_left - kEdge - 10.0f : kModsPx;
        g_mods_px = std::floor(std::max(40.0f, std::min({kModsPx, w, (float)win_h - kEdge - top})));
    }
    const bool hide = g_strip_open || g_any_dock_big || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
    g_any_dock_big = false;   // re-collected by next frame's docks
#ifdef __EMSCRIPTEN__
    static int sent_top = -1, sent_px = -1, sent_hide = -1;
    if ((int)top != sent_top || (int)g_mods_px != sent_px || (int)hide != sent_hide) {
        sent_top = (int)top; sent_px = (int)g_mods_px; sent_hide = hide;
        EM_ASM({
            var m = document.getElementById('mods');
            if (!m) return;
            m.style.setProperty('--mods-edge', $0 + 'px');
            m.style.setProperty('--mods-top', $1 + 'px');
            m.style.setProperty('--mod', $2 + 'px');
            m.style.visibility = $3 ? "hidden" : "visible";
        }, (int)kEdge, sent_top, sent_px, sent_hide);
    }
#else
    (void)win_w; (void)win_h; (void)top; (void)hide;
#endif
}

// ---- Decal: cursor billboard + toast ---------------------------------------------
// While the paint brush holds a decal, a see-through copy of it rides the cursor at the
// brush's size and turn, which is exactly how it will land (it projects straight from
// the camera). The image lives in one 256x256 ImGui texture, the decal stretched into
// it; the quad gives the aspect back. Rebuilt only when the decal or its shape changes.
ImTextureData* g_decal_tex = nullptr;
int g_decal_tex_idx = -1, g_decal_tex_shape = -1;

void decal_billboard(const InputState& input, const AlphaLibrary* lib) {
    const AlphaEntry& e = lib->get(input.active_alpha);
    constexpr int kTex = 256;
    if (!g_decal_tex) {
        g_decal_tex = IM_NEW(ImTextureData)();
        g_decal_tex->Create(ImTextureFormat_RGBA32, kTex, kTex);
        ImGui::RegisterUserTexture(g_decal_tex);
    }
    if (g_decal_tex_idx != input.active_alpha || g_decal_tex_shape != e.shape) {
        g_decal_tex_idx = input.active_alpha;
        g_decal_tex_shape = e.shape;
        const AlphaEntry* cut = (!e.own_alpha && e.shape > 0) ? &lib->get(e.shape) : nullptr;
        if (cut && (cut->is_round || cut->data.empty())) cut = nullptr;
        unsigned char* px = (unsigned char*)g_decal_tex->GetPixels();
        for (int y = 0; y < kTex; y++)
            for (int x = 0; x < kTex; x++) {
                const uint32_t sx = std::min(e.w - 1, (uint32_t)((x + 0.5f) / kTex * e.w));
                const uint32_t sy = std::min(e.h - 1, (uint32_t)((y + 0.5f) / kTex * e.h));
                const uint32_t c = e.rgba[(size_t)sy * e.w + sx];
                const float a = (c >> 24) / 255.0f;
                float shape = a;
                if (cut) {
                    const uint32_t cx = std::min(cut->w - 1, (uint32_t)((x + 0.5f) / kTex * cut->w));
                    const uint32_t cy = std::min(cut->h - 1, (uint32_t)((y + 0.5f) / kTex * cut->h));
                    shape = cut->data[(size_t)cy * cut->w + cx];
                }
                unsigned char* o = px + ((size_t)y * kTex + x) * 4;
                for (int k = 0; k < 3; k++)   // un-premultiply: the texture blends straight alpha
                    o[k] = (unsigned char)std::min(255.0f, ((c >> (8 * k)) & 255u) / std::max(a, 1e-3f) + 0.5f);
                o[3] = (unsigned char)(std::max(0.0f, std::min(1.0f, shape)) * 255.0f + 0.5f);
            }
        if (g_decal_tex->Status == ImTextureStatus_OK) {
            ImTextureRect r = {0, 0, (unsigned short)kTex, (unsigned short)kTex};
            g_decal_tex->Updates.resize(0);   // ImGui resets this list for its font atlas only
            g_decal_tex->Updates.push_back(r);
            g_decal_tex->UpdateRect = r;
            g_decal_tex->SetStatus(ImTextureStatus_WantUpdates);
        }
    }
    if (ImGui::GetIO().WantCaptureMouse) return;   // over a panel: no stamp lands there

    const bool held = input.slider_mode != InputState::SliderMode::NONE;
    const ImVec2 c(held ? (float)input.slider_start_x : (float)input.mouse_x,
                   held ? (float)input.slider_start_y : (float)input.mouse_y);
    // The longer side spans the brush's diameter, as in the paint kernel.
    const float longest = (float)std::max(e.w, e.h), R = input.brush_size;
    const float hu = R * e.w / longest, hv = R * e.h / longest;
    const float cs = std::cos(input.decal_angle), sn = std::sin(input.decal_angle);
    const ImVec2 tu(cs * hu, sn * hu), tv(-sn * hv, cs * hv);   // screen y runs down
    auto corner = [&](float su, float sv) { return ImVec2(c.x + tu.x * su + tv.x * sv, c.y + tu.y * su + tv.y * sv); };
    const ImVec2 p0 = corner(-1, -1), p1 = corner(1, -1), p2 = corner(1, 1), p3 = corner(-1, 1);
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->AddImageQuad(g_decal_tex->GetTexRef(), p0, p1, p2, p3, ImVec2(0, 0), ImVec2(1, 0), ImVec2(1, 1),
                     ImVec2(0, 1), IM_COL32(255, 255, 255, 160));
    dl->AddQuad(p0, p1, p2, p3, IM_COL32(255, 255, 255, 70), 1.0f);
}

// Bottom centre, for as long as the paint brush holds a decal: what it is, how to turn
// it, and (when the image has no transparency) a row of the plain alphas to cut its
// shape with. Not a timed notification: it goes when the decal or the brush does.
void decal_toast(InputState& input, const AlphaLibrary* lib, int win_w, int win_h) {
    const AlphaEntry& e = lib->get(input.active_alpha);
    const float y = (float)win_h - kEdge - 44.0f - 56.0f - 10.0f;   // just above the notifications
    if (!begin_panel("##decalToast", ImVec2(win_w * 0.5f, y), ImVec2(0.5f, 1.0f), ImVec2(16, 10), 6.0f, 12.0f)) {
        end_panel();
        return;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    char line[160];
    std::snprintf(line, sizeof(line), "Decal: %s  \xC2\xB7  paints its own colours  \xC2\xB7  Shift+Q / E turn it",
                  e.name.c_str());
    ImVec2 ts = text_size(UiFont::Sans, 14.0f, line);
    ImVec2 p = ImGui::GetCursorScreenPos();
    text_at(dl, UiFont::Sans, 14.0f, p, g_dos ? cga::light_green : kText, line);
    ImGui::Dummy(ts);
    const char* hint = "Sharper on denser mesh: paint sits on the vertices";
    ImVec2 hs = text_size(UiFont::Sans, 12.0f, hint);
    p = ImGui::GetCursorScreenPos();
    text_at(dl, UiFont::Sans, 12.0f, p, kMuted, hint);
    ImGui::Dummy(hs);
    if (!e.own_alpha) {
        // Shape: tile 0 is the whole rectangle (Round's slot), then every plain alpha.
        p = ImGui::GetCursorScreenPos();
        text_at(dl, UiFont::Sans, 12.0f, ImVec2(p.x, p.y + 8.0f), kMuted, "Shape");
        ImGui::Dummy(ImVec2(text_size(UiFont::Sans, 12.0f, "Shape").x + 4.0f, 28.0f));
        for (int i = 0; i < lib->count(); i++) {
            const AlphaEntry& s = lib->get(i);
            if (s.is_decal()) continue;
            ImGui::SameLine();
            ImGui::PushID(i);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##shape", ImVec2(28, 28))) input.decal_shape_pick = i;
            if (i == e.shape) dl->AddRectFilled(ImVec2(at.x - 2, at.y - 2), ImVec2(at.x + 30, at.y + 30), kAccent, rad(5.0f));
            if (i == 0) {
                dl->AddRectFilled(at, ImVec2(at.x + 28, at.y + 28), IM_COL32(0, 0, 0, 255));
                dl->AddRectFilled(ImVec2(at.x + 6, at.y + 9), ImVec2(at.x + 22, at.y + 19), IM_COL32(236, 236, 240, 255));
            } else {
                draw_alpha_preview(dl, at, 28.0f, s.preview, true);
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i == 0 ? "Whole image" : s.name.c_str());
            ImGui::PopID();
        }
    }
    end_panel();
}

void draw_modern_ui(InputState& input, int win_w, int win_h, const AlphaLibrary* alpha_lib,
                    MultiresInfo mres, const SkinStats& stats) {
    // DOS and Y2K don't bounce: neither era did.
    g_motion = !g_dos && !g_y2k && input.ui_motion;

    if (g_y2k) {
        draw_y2k_ui(input, win_w, win_h, alpha_lib, mres, stats);
    } else {
        // Sculpt and Select bracket their meshes instead (draw_scene_brackets).
        if (input.ui_viewfinder && input.interaction_mode != InputState::InteractionMode::EDIT
            && input.interaction_mode != InputState::InteractionMode::SELECT) viewfinder(win_w, win_h);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        file_panel(input, stats);   // first: the rail hangs below it
        rail(input, win_h, alpha_lib);
        command_panel(input, win_w, win_h, mres, stats);
        float bh = brush_panel(input, win_h);
        options_panel(input, win_h);
        status_panel(input, win_w, win_h, stats, mres, std::max(g_brush_right, g_opts_right), bh);
        place_touch_mods(input, win_w, win_h);
        ImGui::PopStyleVar();
    }
    if (input.decal_brush && alpha_lib->get(input.active_alpha).is_decal()) {
        decal_billboard(input, alpha_lib);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        decal_toast(input, alpha_lib, win_w, win_h);
        ImGui::PopStyleVar();
    }

    // Paint colour wheel at the cursor on right-click (same trigger as classic).
    {
        const bool smooth_on = input.is_smooth_active();
        static bool prev_rmb = false;
        bool rmb_edge = input.mouse2_down && !prev_rmb;
        prev_rmb = input.mouse2_down;
        // The brush stays Paint underneath other modes (retopo's right-click is its own
        // menu), so the mode has to be the sculpt/paint one too.
        if (input.current_brush == BrushType::PAINT && !smooth_on && rmb_edge &&
            input.interaction_mode == InputState::InteractionMode::EDIT &&
            !input.zoom_modifier_held()) {
            paint_square_next_pos(input, 12.0f, 12.0f);   // begin_skin_popup's padding
            ImGui::OpenPopup("##paintswatch");
        }
        if (begin_skin_popup("##paintswatch", ImVec2(12, 12), false)) {
            draw_paint_square(input);
            if (input.paint_stipple_active) {
                ImGui::Separator();
                draw_stipple_options(input.paint_stipple, false, true);
            }
            end_skin_popup();
        }
        // Stipple: its jitter / scatter knobs at the cursor, same trigger.
        if (input.current_brush == BrushType::STIPPLE && !smooth_on && rmb_edge &&
            input.interaction_mode == InputState::InteractionMode::EDIT &&
            !input.zoom_modifier_held()) {
            ImGui::SetNextWindowPos(ImVec2((float)input.mouse_x, (float)input.mouse_y));
            ImGui::OpenPopup("##stipplepop");
        }
        if (begin_skin_popup("##stipplepop", ImVec2(14, 12), false)) {
            draw_stipple_options(input.stipple, false);
            end_skin_popup();
        }
    }

    notifications(input, win_w, win_h);
    slider_hud(input);
}

// ============================ Dialogs ========================================
// The remesh and SDF-merge prompts as real dialogs in the active skin, replacing the
// classic bitmap text for Modern, DOS and Y2K. Every button calls press_dialog_key,
// so clicking and pressing the key printed on the button are the same code path —
// the keyboard flow is unchanged.
namespace {

enum class Tone { Ok, Warn, Danger };

ImU32 tone_col(Tone t) {
    if (g_dos) return t == Tone::Ok ? cga::light_green : t == Tone::Warn ? cga::yellow : cga::light_red;
    if (g_y2k) return t == Tone::Ok ? IM_COL32(0x9F, 0xE0, 0x8A, 255) : t == Tone::Warn ? y2k::amber : kAlert;
    return t == Tone::Ok ? IM_COL32(0x8B, 0xE0, 0xA4, 255) : t == Tone::Warn ? kUnsaved : kAlert;
}

// One line of text at the cursor, laid out like ImGui::Text but in the skin's faces.
void dlg_text(UiFont f, float px, ImU32 col, const char* s) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::Dummy(text_size(f, px, s));
    text_at(ImGui::GetWindowDrawList(), f, px, p, col, s);
}

// A row label: fixed width so the controls after it line up, centred on the row height.
void dlg_label(const char* s, float w, float h) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImVec2 ts = text_size(UiFont::Sans, 13.0f, s);
    ImGui::Dummy(ImVec2(w, h));
    text_at(ImGui::GetWindowDrawList(), UiFont::Sans, 13.0f, ImVec2(p.x, p.y + (h - ts.y) * 0.5f),
            kMuted, title_case(s));
}

float dlg_min_w() { return g_dos ? 560.0f : (g_y2k ? 380.0f : 420.0f); }
float dlg_row_h() { return g_dos ? 32.0f : (g_y2k ? 26.0f : 32.0f); }

// Keyboard pick across a dialog's answer buttons: a bracket sits on one of them,
// Left / Right move it, Enter presses it. It opens on the default (primary) button
// and follows the mouse when the mouse moves onto another. Only buttons with a key
// letter take part (the answers), so steppers and dropdowns are skipped. Enter goes
// through press_dialog_key with that letter, the same path as a click or the key.
struct DlgNav {
    bool active = false;   // a dialog is being drawn this frame
    int count = 0, focus = -1;
    int keys[8];           // GLFW key per answer button (GLFW keys are ASCII for A-Z, '-')
    ImVec2 a[8], b[8];     // where each was drawn
};
DlgNav g_nav;

// A dialog button with its key printed inside it. primary = the default action
// (accent tile), danger = the destructive one (alert-coloured text).
float dlg_button_w(const char* label, const char* key) {
    const float padx = g_dos ? 14.0f : 16.0f, gap = 10.0f;
    float w = padx * 2.0f + text_size(UiFont::SansSemibold, 14.0f, title_case(label)).x;
    if (key) w += gap + text_size(UiFont::Mono, 12.0f, key).x + 10.0f;
    return w;
}

bool dlg_button(const char* id, const char* label, const char* key, bool primary,
                bool danger = false) {
    char lab[64];
    std::snprintf(lab, sizeof lab, "%s", title_case(label));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const UiFont lf = UiFont::SansSemibold;
    ImVec2 ls = text_size(lf, 14.0f, lab);
    ImVec2 ks = key ? text_size(UiFont::Mono, 12.0f, key) : ImVec2(0, 0);
    const float padx = g_dos ? 14.0f : 16.0f, gap = 10.0f, badge = key ? ks.x + 10.0f : 0.0f;
    ImVec2 size(dlg_button_w(label, key), dlg_row_h());

    ImVec2 pos = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(id, size);
    bool hovered = ImGui::IsItemHovered();
    bool held = ImGui::IsItemActive();
    ImVec2 a = pos, b(pos.x + size.x, pos.y + size.y);
    ImU32 tcol, kcol;

    if (g_y2k) {
        gloss_tile(dl, a, b, 4.0f, primary, hovered, held);
        tcol = primary ? y2k::on_text : (danger ? kAlert : y2k::text);
        kcol = primary ? with_alpha(y2k::on_text, 0.7f) : y2k::muted;
    } else if (g_dos) {
        // Turbo-style button: hard black shadow that the button "presses" into.
        if (held) { a.x += 3; a.y += 3; b.x += 3; b.y += 3; }
        else dl->AddRectFilled(ImVec2(a.x + 4, a.y + 4), ImVec2(b.x + 4, b.y + 4), cga::black);
        ImU32 bg = primary ? cga::light_cyan : (hovered ? IM_COL32(0x55, 0x55, 0xFF, 255) : cga::blue);
        dl->AddRectFilled(a, b, bg);
        if (hovered) dl->AddRect(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, b.y - 1), cga::white, 0.0f, 0, 2.0f);
        tcol = primary ? cga::black : (danger ? cga::light_red : cga::white);
        kcol = primary ? cga::black : cga::yellow;
    } else {
        float s = spring(ImGui::GetItemID(), held ? 0.95f : 1.0f, held ? 1400.0f : 520.0f);
        ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
        a = ImVec2(c.x - size.x * 0.5f * s, c.y - size.y * 0.5f * s);
        b = ImVec2(c.x + size.x * 0.5f * s, c.y + size.y * 0.5f * s);
        const float r = 8.0f;
        if (primary) {
            int v0 = dl->VtxBuffer.Size;
            dl->AddRectFilled(a, b, kAccent, r);
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, a,
                                                          ImVec2(a.x, b.y), kAccentHi, kAccentLo);
            dl->AddLine(ImVec2(a.x + r, a.y + 1.0f), ImVec2(b.x - r, a.y + 1.0f),
                        IM_COL32(255, 255, 255, 89), 1.0f);
        } else {
            dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, hovered ? 28 : 15), r);
            dl->AddRect(a, b, danger ? with_alpha(kAlert, 0.55f) : kBorder, r);
        }
        if (held) dl->AddRectFilled(a, b, IM_COL32(0, 0, 0, 46), r);
        tcol = primary ? IM_COL32_WHITE : (danger ? kAlert : kText);
        kcol = primary ? IM_COL32(255, 255, 255, 190) : kStatus;
    }

    const float ty = a.y + (b.y - a.y - ls.y) * 0.5f;
    text_at(dl, lf, 14.0f, ImVec2(a.x + padx, ty), tcol, lab);
    if (key) {
        ImVec2 k0(a.x + padx + ls.x + gap, a.y + (b.y - a.y - ks.y - 2.0f) * 0.5f);
        ImVec2 k1(k0.x + badge, k0.y + ks.y + 2.0f);
        if (!g_dos) dl->AddRect(k0, k1, with_alpha(kcol, 0.45f), g_y2k ? 2.0f : 4.0f);
        text_at(dl, UiFont::Mono, 12.0f, ImVec2(k0.x + 5.0f, k0.y + 1.0f), kcol, key);
    }
    if (g_nav.active && key && key[0] && !key[1] && g_nav.count < 8) {
        const int i = g_nav.count++;
        g_nav.keys[i] = std::toupper((unsigned char)key[0]);
        g_nav.a[i] = a; g_nav.b[i] = b;
        if (g_nav.focus < 0 && primary) g_nav.focus = i;
        const ImVec2 md = ImGui::GetIO().MouseDelta;
        if (hovered && (md.x != 0.0f || md.y != 0.0f)) g_nav.focus = i;
    }
    return clicked;
}

// Two-state option (extractor, adaptive): the skin's toggle look.
// Inside BeginDisabled it fades like ImGui's own widgets: BeginDisabled only dims what is drawn
// in the style's colours, and these paint their own, so a switched-off row (Rings, Quality, Levels
// after) looked live, its pick still lit. Everything the button drew gets DisabledAlpha.
bool dlg_toggle(const char* label, bool on) {
    const bool dis = (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const int v0 = dl->VtxBuffer.Size;
    bool clicked;
    if (!g_y2k) clicked = chip(label, on, dlg_row_h(), !dis);
    else {
        ImVec2 ts = ysize(true, 11.0f, label);
        ImVec2 size(ts.x + 22.0f, dlg_row_h());
        ImVec2 a = ImGui::GetCursorScreenPos();
        clicked = ImGui::InvisibleButton(label, size);
        ImVec2 b(a.x + size.x, a.y + size.y);
        gloss_tile(dl, a, b, 4.0f, on, ImGui::IsItemHovered(), ImGui::IsItemActive());
        ytext(dl, true, 11.0f, ImVec2(a.x + 11.0f, a.y + (size.y - ts.y) * 0.5f),
              on ? y2k::on_text : y2k::text, label, !on);
    }
    if (dis) {
        const float k = ImGui::GetStyle().DisabledAlpha;
        for (int i = v0; i < dl->VtxBuffer.Size; ++i) {
            ImU32& c = dl->VtxBuffer[i].col;
            const ImU32 al = (ImU32)((float)((c >> IM_COL32_A_SHIFT) & 0xFF) * k + 0.5f);
            c = (c & ~IM_COL32_A_MASK) | (al << IM_COL32_A_SHIFT);
        }
    }
    return clicked;
}

// Progress bar, t in 0..1.
void dlg_bar(float w, float t) {
    t = std::max(0.0f, std::min(1.0f, t));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 a = ImGui::GetCursorScreenPos();
    const float h = g_dos ? 16.0f : (g_y2k ? 14.0f : 6.0f);
    ImGui::Dummy(ImVec2(w, h));
    ImVec2 b(a.x + w, a.y + h), f(a.x + w * t, b.y);
    if (g_y2k) {
        inset(dl, a, b, 3.0f);
        if (t > 0.0f) vgrad(dl, ImVec2(a.x + 1, a.y + 1), ImVec2(f.x - 1, f.y - 1), y2k::orange_hi, y2k::orange_lo, 2.0f);
    } else if (g_dos) {
        dl->AddRectFilled(a, b, cga::dark_gray);
        dl->AddRectFilled(a, f, cga::light_green);
    } else {
        dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 26), 3.0f);
        if (t > 0.0f) dl->AddRectFilled(a, f, kAccentHi, 3.0f);
    }
}

// The rescue-snapshot line both prompts carry: what Undo can and can't take back. The
// Y is the user's consent to any bake, so the cost has to be on screen before it.
void dlg_rescue_line(int levels_to_bake) {
    char line[160];
    Tone t;
    if (levels_to_bake < 0) {
        std::snprintf(line, sizeof line, "Too big to keep a revert copy - save first (%s)",
                      live_key_label(KeyAction::SAVE));
        t = Tone::Danger;
    } else if (levels_to_bake > 0) {
        std::snprintf(line, sizeof line, "Bakes down %d subdiv level%s first, then %s can revert",
                      levels_to_bake, levels_to_bake == 1 ? "" : "s", live_key_label(KeyAction::UNDO));
        t = Tone::Warn;
    } else {
        std::snprintf(line, sizeof line, "%s reverts this for 3 strokes", live_key_label(KeyAction::UNDO));
        t = Tone::Ok;
    }
    dlg_text(UiFont::Sans, 13.0f, tone_col(t), line);
}

// TL;DR hover note for the button just drawn, in the skin's own tooltip.
void dlg_tip(const char* tip) {
    if (ImGui::IsItemHovered())
        tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below, tip, nullptr);
}

// Dropdown for one of the SDF dialog's Pattern rows (sdf.h): the face is a dialog
// button showing the live pick with a caret, the list is the skin's popup of toggles,
// one per entry, each with its tip. The row's shipped default reads "(default)".
// Returns the picked index, or -1.
int dlg_combo(const char* id, const SdfRow& row, int cur) {
    if (!sdf_row_shown(row, cur)) cur = row.def;
    char face[96];
    // Trailing spaces leave room for the caret drawn over the button's right end.
    std::snprintf(face, sizeof face, "%s%s    ", row.items[cur].name, cur == row.def ? " (default)" : "");
    char bid[48], pid[48];
    std::snprintf(bid, sizeof bid, "##cb%s", id);
    std::snprintf(pid, sizeof pid, "##cbp%s", id);
    if (dlg_button(bid, face, nullptr, false)) ImGui::OpenPopup(pid);
    dlg_tip(row.items[cur].tip);
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    {
        const float s = 4.5f, cx = b.x - 18.0f, cy = (a.y + b.y) * 0.5f;
        const ImU32 col = g_dos ? cga::yellow : (g_y2k ? y2k::text : kText);
        ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(cx - s, cy - s * 0.5f), ImVec2(cx + s, cy - s * 0.5f),
                                                      ImVec2(cx, cy + s * 0.6f), col);
    }
    int picked = -1;
    ImGui::SetNextWindowPos(ImVec2(a.x, b.y + 4.0f), ImGuiCond_Appearing);
    if (begin_skin_popup(pid, ImVec2(8.0f, 8.0f), false)) {
        for (int i = 0; i < row.count; i++) {
            if (!sdf_row_shown(row, i)) continue;
            char lab[96];
            std::snprintf(lab, sizeof lab, "%s%s", row.items[i].name, i == row.def ? " (default)" : "");
            ImGui::PushID(i);
            if (dlg_toggle(lab, i == cur)) { picked = i; ImGui::CloseCurrentPopup(); }
            ImGui::PopID();
            dlg_tip(row.items[i].tip);
        }
        end_skin_popup();
    }
    return picked;
}

void dlg_title(const char* s) {
    dlg_text(UiFont::SansSemibold, 16.0f, title_col(), title_case(s));
}

// Opens / closes a modal to follow `want` (the InputState flag the keys also drive),
// and paints the skin's panel under it. The modal also dims the viewport and keeps
// clicks off the canvas while it is up.
bool begin_dialog(const char* id, bool want, int win_w, int win_h) {
    const bool open = ImGui::IsPopupOpen(id);
    if (want && !open) { ImGui::OpenPopup(id); g_nav.focus = -1; }   // fresh: bracket on the default
    else if (!want && !open) return false;
    ImGui::SetNextWindowPos(ImVec2(win_w * 0.5f, win_h * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, g_dos ? ImVec2(24, 20) : ImVec2(26, 22));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10, 10));
    const ImGuiWindowFlags f = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize |
                               ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                               ImGuiWindowFlags_NoScrollbar;
    bool vis = ImGui::BeginPopupModal(id, nullptr, f);
    if (vis && !want) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        vis = false;
    }
    if (!vis) {
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
        return false;
    }
    window_panel(16.0f);
    // Minimum width, so a short prompt doesn't make a cramped box.
    ImGui::Dummy(ImVec2(dlg_min_w(), 0.0f));
    g_nav.active = true;
    g_nav.count = 0;
    return true;
}
void end_dialog() {
    int press = 0;
    if (g_nav.count > 0) {
        DlgNav& n = g_nav;
        if (n.focus < 0 || n.focus >= n.count) n.focus = 0;
        // Focused = no dropdown of this dialog is open over it; not on the frame it
        // appears, so the keypress that opened it can't also answer it.
        if (ImGui::IsWindowFocused() && !ImGui::IsWindowAppearing()) {
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))  n.focus = (n.focus + n.count - 1) % n.count;
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) n.focus = (n.focus + 1) % n.count;
            if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
                press = n.keys[n.focus];
        }
        // The bracket: an outline hugging the button's own edge, same corner radius,
        // drawn just outside it so the button's face and border stay as they are.
        const float o = g_dos ? 1.5f : 1.0f, t = 2.0f;
        const ImVec2 a(n.a[n.focus].x - o, n.a[n.focus].y - o);
        const ImVec2 b(n.b[n.focus].x + o, n.b[n.focus].y + o);
        const float r = g_dos ? 0.0f : (g_y2k ? 4.0f : 8.0f) + o;
        const ImU32 col = g_dos ? cga::yellow : (g_y2k ? y2k::text : kText);
        ImGui::GetWindowDrawList()->AddRect(a, b, col, r, 0, t);
    }
    g_nav.active = false;
    g_nav.count = 0;
    ImGui::EndPopup();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    if (press) press_dialog_key(press);   // Enter = the bracketed button's own key
}

}  // namespace

void draw_skin_dialogs(InputState& input, int win_w, int win_h, const DialogInfo& info) {
    // ---- Reset settings: confirm ---- Centred, Cancel is the default.
    if (begin_dialog("##dlgReset", input.reset_confirm_pending, win_w, win_h)) {
        const float avail = ImGui::GetContentRegionAvail().x;
        auto centre = [&](float w) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail - w) * 0.5f));
        };
        const char* title = "Reset all settings?";
        const char* l1 = "Both profiles, colours, display options and key bindings";
        const char* l2 = "go back to factory values. Your sculpt is not touched.";
        centre(text_size(UiFont::SansSemibold, 16.0f, title_case(title)).x);
        dlg_title(title);
        centre(text_size(UiFont::Sans, 13.0f, l1).x);
        dlg_text(UiFont::Sans, 13.0f, kMuted, l1);
        centre(text_size(UiFont::Sans, 13.0f, l2).x);
        dlg_text(UiFont::Sans, 13.0f, kMuted, l2);
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        const float sp = ImGui::GetStyle().ItemSpacing.x;
        centre(dlg_button_w("Reset", "Y") + dlg_button_w("Cancel", "N") + sp);
        if (dlg_button("##rsY", "Reset", "Y", false, true)) press_dialog_key(GLFW_KEY_Y);
        dlg_tip("Wipe your settings and bindings");
        ImGui::SameLine();
        if (dlg_button("##rsN", "Cancel", "N", true)) press_dialog_key(GLFW_KEY_N);
        dlg_tip("Keep everything as it is (Esc works too)");
        end_dialog();
    }

    // ---- Quad dyntopo on a mesh with levels: collapse them? ---- Centred, Cancel is the default.
    if (begin_dialog("##dlgQdtCollapse", input.qdt_collapse_confirm_pending, win_w, win_h)) {
        const float avail = ImGui::GetContentRegionAvail().x;
        auto centre = [&](float w) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail - w) * 0.5f));
        };
        const char* title = "Collapse subdivision levels?";
        const char* l1 = "Dyntopo works on a single level.";
        char l2[96];
        std::snprintf(l2, sizeof l2, "L%d (%u %s) becomes the mesh; the other levels go.",
                      input.qdt_collapse_level, input.qdt_collapse_quads, input.qdt_collapse_tris ? "triangles" : "quads");
        centre(text_size(UiFont::SansSemibold, 16.0f, title_case(title)).x);
        dlg_title(title);
        centre(text_size(UiFont::Sans, 13.0f, l1).x);
        dlg_text(UiFont::Sans, 13.0f, kMuted, l1);
        centre(text_size(UiFont::Sans, 13.0f, l2).x);
        dlg_text(UiFont::Sans, 13.0f, kMuted, l2);
        dlg_rescue_line(info.levels_to_bake);
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        const float sp = ImGui::GetStyle().ItemSpacing.x;
        centre(dlg_button_w("Collapse", "Y") + dlg_button_w("Cancel", "N") + sp);
        if (dlg_button("##qcY", "Collapse", "Y", false, true)) press_dialog_key(GLFW_KEY_Y);
        dlg_tip("Keep this level as the mesh and sculpt it with dyntopo");
        ImGui::SameLine();
        if (dlg_button("##qcN", "Cancel", "N", true)) press_dialog_key(GLFW_KEY_N);
        dlg_tip("Keep the levels; dyntopo stays off on this mesh (Esc works too)");
        end_dialog();
    }

    // ---- Subdivision past the heavy line: confirm ---- Centred, Nope is the default.
    if (begin_dialog("##dlgSubdiv", input.subdiv_confirm_pending, win_w, win_h)) {
        const float avail = ImGui::GetContentRegionAvail().x;
        auto centre = [&](float w) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail - w) * 0.5f));
        };
        // The merge prompt's skull, bigger and flashing. Pixels, not a glyph (see there).
        static const char* const kSkull[7] = {
            ".#####.", "#######", "#..#..#", "#..#..#", "#######", ".##.##.", ".#.#.#.",
        };
        const float px = 6.0f, skull = 7.0f * px;
        centre(skull);
        {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(skull, skull));
            if (std::fmod(ImGui::GetTime(), 0.8) < 0.5) {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                const float sx = std::floor(p.x), sy = std::floor(p.y);
                for (int r = 0; r < 7; r++)
                    for (int c = 0; c < 7; c++)
                        if (kSkull[r][c] == '#')
                            dl->AddRectFilled(ImVec2(sx + c * px, sy + r * px),
                                              ImVec2(sx + (c + 1) * px, sy + (r + 1) * px), kAlert);
            }
        }
        const char* title = "Subdivision Levels Critical";
        char l1[96];
        std::snprintf(l1, sizeof l1, "The next level is %.1fM triangles. It may crawl, or not fit at all.",
                      (double)input.subdiv_confirm_tris / 1e6);
        char l2[96];
        std::snprintf(l2, sizeof l2, "Settings has this card at %d GB of graphics memory. Proceed?",
                      input.gpu_memory_gb);
        centre(text_size(UiFont::SansSemibold, 16.0f, title_case(title)).x);
        dlg_title(title);
        centre(text_size(UiFont::Sans, 13.0f, l1).x);
        dlg_text(UiFont::Sans, 13.0f, kMuted, l1);
        centre(text_size(UiFont::Sans, 13.0f, l2).x);
        dlg_text(UiFont::Sans, 13.0f, kMuted, l2);
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        const float sp = ImGui::GetStyle().ItemSpacing.x;
        centre(dlg_button_w("Yolo", "Y") + dlg_button_w("Nope", "N") + sp);
        if (dlg_button("##sdY", "Yolo", "Y", false, true)) press_dialog_key(GLFW_KEY_Y);
        dlg_tip("Subdivide anyway. Save first if the sculpt matters");
        ImGui::SameLine();
        if (dlg_button("##sdN", "Nope", "N", true)) press_dialog_key(GLFW_KEY_N);
        dlg_tip("Stay at this level (Esc works too)");
        end_dialog();
    }

    // ---- Drag and drop: open the dropped file ---- (Recents and Recover reuse it.)
    if (begin_dialog("##dlgDrop", input.drop_confirm_pending, win_w, win_h)) {
        const float avail = ImGui::GetContentRegionAvail().x;
        auto centre = [&](float w) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail - w) * 0.5f));
        };
        const char* path = input.drop_path;
        const char* base = std::strrchr(path, '/');
        const char* bs = std::strrchr(path, '\\');
        if (bs && (!base || bs > base)) base = bs;
        base = base ? base + 1 : path;
        const bool add = input.drop_appendable();
        char title[160];
        // Capped well short of title_case's 64-char buffer (the DOS skin upper-cases).
        std::snprintf(title, sizeof title, "Open %.48s?", base);
        const char* note = add ? "Replace the scene with it, or add it beside what's there."
                               : "It replaces the scene; anything not saved is lost.";
        centre(text_size(UiFont::SansSemibold, 16.0f, title_case(title)).x);
        dlg_title(title);
        centre(text_size(UiFont::Sans, 13.0f, note).x);
        dlg_text(UiFont::Sans, 13.0f, kMuted, note);
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        const float sp = ImGui::GetStyle().ItemSpacing.x;
        centre((add ? dlg_button_w("Add", "A") + sp : 0.0f)
               + dlg_button_w("Replace", "Y") + dlg_button_w("Cancel", "N") + sp);
        if (add) {
            if (dlg_button("##drA", "Add", "A", true)) press_dialog_key(GLFW_KEY_A);
            dlg_tip("Add it to the scene as a new mesh; nothing here changes");
            ImGui::SameLine();
        }
        if (dlg_button("##drY", "Replace", "Y", !add, true)) press_dialog_key(GLFW_KEY_Y);
        dlg_tip("Open it in place of the scene, without saving this one");
        ImGui::SameLine();
        if (dlg_button("##drN", "Cancel", "N", false)) press_dialog_key(GLFW_KEY_N);
        dlg_tip("Keep the scene as it is (Esc works too)");
        end_dialog();
    }

    // ---- Quit ---- Everything centred. Save & Quit saves first: a project with no
    // file yet gets the Save window, and the app closes once that save lands.
    if (begin_dialog("##dlgQuit", input.quit_requested, win_w, win_h)) {
        const float avail = ImGui::GetContentRegionAvail().x;
        auto centre = [&](float w) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail - w) * 0.5f));
        };
        // quit_to_new: the same three answers, but the app stays and starts over
        // (File > New with unsaved work, and Esc in the browser).
        const bool to_new = input.quit_to_new;
        const char* title = to_new ? "Start a new project?" : "Quit Chisel Weasel?";
        const char* note = "Anything not saved is lost.";
        const char* save_l = to_new ? "Save & New" : "Save & Quit";
        const char* go_l   = to_new ? "Discard" : "Quit";
        centre(text_size(UiFont::SansSemibold, 16.0f, title_case(title)).x);
        dlg_title(title);
        centre(text_size(UiFont::Sans, 13.0f, note).x);
        dlg_text(UiFont::Sans, 13.0f, kMuted, note);
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        const float sp = ImGui::GetStyle().ItemSpacing.x;
        centre(dlg_button_w(save_l, "S") + dlg_button_w(go_l, "Y") + dlg_button_w("Cancel", "N") + sp * 2.0f);
        if (dlg_button("##qS", save_l, "S", true)) press_dialog_key(GLFW_KEY_S);
        dlg_tip(to_new ? "Save, then start fresh (asks for a name if the work has no file yet)"
                       : "Save, then close (asks for a name if the work has no file yet)");
        ImGui::SameLine();
        if (dlg_button("##qY", go_l, "Y", false, true)) press_dialog_key(GLFW_KEY_Y);
        dlg_tip(to_new ? "Throw this work away and start with a fresh sphere" : "Close without saving");
        ImGui::SameLine();
        if (dlg_button("##qN", "Cancel", "N", false)) press_dialog_key(GLFW_KEY_N);
        dlg_tip("Back to sculpting (Esc works too)");
        end_dialog();
    }

    // ---- About (File menu) ----
    if (begin_dialog("##dlgAbout", input.about_open, win_w, win_h)) {
        const float avail = ImGui::GetContentRegionAvail().x;
        auto centre = [&](float w) {
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail - w) * 0.5f));
        };
#ifdef CHISEL_VERSION
        const char* ver = CHISEL_VERSION;
#else
        const char* ver = "dev";
#endif
        const char* l1 = "A fast, spartan sculpting app.";
        const char* l2 = "github.com/t4paN/chisel-sculpt";
        centre(text_size(UiFont::SansSemibold, 16.0f, title_case("Chisel Weasel")).x);
        dlg_title("Chisel Weasel");
        centre(text_size(UiFont::Mono, 13.0f, ver).x);
        dlg_text(UiFont::Mono, 13.0f, kUnsaved, ver);
        centre(text_size(UiFont::Sans, 13.0f, l1).x);
        dlg_text(UiFont::Sans, 13.0f, kMuted, l1);
        centre(text_size(UiFont::Sans, 13.0f, l2).x);
        dlg_text(UiFont::Sans, 13.0f, kMuted, l2);
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        centre(dlg_button_w("Close", "N"));
        if (dlg_button("##abN", "Close", "N", true)) press_dialog_key(GLFW_KEY_N);
        end_dialog();
    }

    // ---- Remesh: confirm ----
    // (only when the key has something to ask first: app_ops.cpp, app_remesh_whole)
    if (begin_dialog("##dlgRemesh", input.remesh_confirm_pending, win_w, win_h)) {
        dlg_title(input.remesh_ask[0]);
        dlg_text(UiFont::Sans, 13.0f, kMuted, input.remesh_ask[1]);
        dlg_rescue_line(info.levels_to_bake);
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        if (dlg_button("##rmY", "Remesh", "Y", true)) press_dialog_key(GLFW_KEY_Y);
        dlg_tip("Go ahead");
        ImGui::SameLine();
        if (dlg_button("##rmN", "Cancel", "N", false)) press_dialog_key(GLFW_KEY_N);
        dlg_tip("Close, change nothing");
        end_dialog();
    }

    // ---- Remesh: running (a job across frames, one pass per frame, so the bar moves) ----
    if (begin_dialog("##dlgRemeshRun", input.remesh_in_progress, win_w, win_h)) {
        char line[48];
        std::snprintf(line, sizeof line, "%s  %d%%",
                      input.rebuild_levels_running ? "Rebuilding levels..." : "Remeshing...",
                      (int)(input.remesh_progress * 100.0f + 0.5f));
        dlg_title(line);
        dlg_bar(dlg_min_w(), input.remesh_progress);
        end_dialog();
    }

    // ---- SDF merge: confirm ----
    if (begin_dialog("##dlgMerge", input.voxel_merge_confirm_pending, win_w, win_h)) {
        char line[160];
        if (info.n_cut)
            std::snprintf(line, sizeof line, "SDF-remesh %d mesh%s into one, carved by %d Cut part%s?",
                          info.n_selected, info.n_selected == 1 ? "" : "es", info.n_cut, info.n_cut == 1 ? "" : "s");
        else
            std::snprintf(line, sizeof line, "SDF-remesh %d mesh%s into one watertight mesh?",
                          info.n_selected, info.n_selected == 1 ? "" : "es");
        dlg_title(line);
        dlg_rescue_line(info.levels_to_bake);
        ImGui::Dummy(ImVec2(0.0f, 2.0f));

        const float row_h = dlg_row_h();
        float label_w = text_size(UiFont::Sans, 13.0f, title_case("Detail")).x;
        for (const char* l : { "Mode", "Pattern", "Poles", "Close holes", "Keep detail", "Levels after" })
            label_w = std::max(label_w, text_size(UiFont::Sans, 13.0f, title_case(l)).x);
        if (info.has_density)
            label_w = std::max(label_w, text_size(UiFont::Sans, 13.0f, title_case("Remesh after")).x);
        label_w += 18.0f;
        const ImU32 hint = g_dos ? cga::dark_gray : kDim;
        auto key_hint = [&](const char* k) {
            ImGui::SameLine(0.0f, 14.0f);
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImVec2 ks = text_size(UiFont::Mono, 12.0f, k);
            ImGui::Dummy(ImVec2(ks.x, row_h));
            text_at(ImGui::GetWindowDrawList(), UiFont::Mono, 12.0f,
                    ImVec2(p.x, p.y + (row_h - ks.y) * 0.5f), hint, k);
        };

        // Detail: what the merge will make, not the size of its grid. Same steps as [ / ].
        auto tri_text = [](char* out, size_t cap, uint64_t n) {
            if (n >= 1000000) std::snprintf(out, cap, "%.1fM", (double)n / 1e6);
            else              std::snprintf(out, cap, "%dk", (int)std::lround((double)n / 1e3));
        };
        dlg_label("Detail", label_w, row_h);
        ImGui::SameLine(0.0f, 0.0f);
        if (dlg_button("##resDn", "-", nullptr, false)) press_dialog_key(GLFW_KEY_LEFT_BRACKET);
        dlg_tip("Fewer triangles: faster, closes more small gaps");
        ImGui::SameLine();
        {
            char n[16], v[32];
            tri_text(n, sizeof n, voxel_merge_estimate_tris(info.merge_area, info.merge_extent,
                                                            input.voxel_merge_resolution));
            std::snprintf(v, sizeof v, "~%s tris", n);
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImVec2 vs = text_size(UiFont::MonoMedium, 15.0f, "~000k tris");
            ImVec2 ts = text_size(UiFont::MonoMedium, 15.0f, v);
            ImGui::Dummy(ImVec2(vs.x + 8.0f, row_h));
            text_at(ImGui::GetWindowDrawList(), UiFont::MonoMedium, 15.0f,
                    ImVec2(p.x + (vs.x + 8.0f - ts.x) * 0.5f, p.y + (row_h - ts.y) * 0.5f),
                    g_dos ? cga::light_green : (g_y2k ? y2k::value : kText), v);
        }
        ImGui::SameLine();
        if (dlg_button("##resUp", "+", nullptr, false)) press_dialog_key(GLFW_KEY_RIGHT_BRACKET);
        dlg_tip("More triangles: more shape, slower");
        if (input.voxel_merge_resolution >= 512) {
            // The top step gets a skull in its brackets. Pixels, not a glyph: the UI fonts
            // may not have one, and undrawn holes work on every skin's background.
            static const char* const kSkull[7] = {
                ".#####.",
                "#######",
                "#..#..#",
                "#..#..#",
                "#######",
                ".##.##.",
                ".#.#.#.",
            };
            const float px = 2.0f, skull = 7.0f * px, gap = 3.0f;
            ImGui::SameLine(0.0f, 14.0f);
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const ImVec2 bs = text_size(UiFont::Mono, 12.0f, "[");
            ImGui::Dummy(ImVec2(bs.x * 2.0f + gap * 2.0f + skull, row_h));
            dlg_tip("Top step: a long merge and a very heavy mesh");
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float by = p.y + (row_h - bs.y) * 0.5f;
            text_at(dl, UiFont::Mono, 12.0f, ImVec2(p.x, by), hint, "[");
            text_at(dl, UiFont::Mono, 12.0f, ImVec2(p.x + bs.x + gap * 2.0f + skull, by), hint, "]");
            const float sx = std::floor(p.x + bs.x + gap), sy = std::floor(p.y + (row_h - skull) * 0.5f);
            for (int r = 0; r < 7; r++)
                for (int c = 0; c < 7; c++)
                    if (kSkull[r][c] == '#')
                        dl->AddRectFilled(ImVec2(sx + c * px, sy + r * px),
                                          ImVec2(sx + (c + 1) * px, sy + (r + 1) * px), kAlert);
        } else {
            key_hint("[ ]");
        }
        {
            char src[16], note[96];
            tri_text(src, sizeof src, info.merge_tris);
            const float secs = voxel_merge_estimate_seconds(input.voxel_merge_resolution);
            int at = std::snprintf(note, sizeof note, "source %s, grid %d", src, input.voxel_merge_resolution);
            if (secs >= 1.0f) std::snprintf(note + at, sizeof note - at, ", about %d s", (int)std::lround(secs));
            dlg_label("", label_w, row_h);
            ImGui::SameLine(0.0f, 0.0f);
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImVec2 ns = text_size(UiFont::Mono, 12.0f, note);
            ImGui::Dummy(ImVec2(ns.x, row_h));
            text_at(ImGui::GetWindowDrawList(), UiFont::Mono, 12.0f,
                    ImVec2(p.x, p.y + (row_h - ns.y) * 0.5f), hint, note);
        }

        // How the merge lays its triangles; G cycles. (Mode and Poles rows removed 2026-12-01:
        // always Marching Cubes, pole clean-up always on, both had nothing left to choose.)
        dlg_label(sdf_pattern_row().label, label_w, row_h);
        ImGui::SameLine(0.0f, 0.0f);
        {
            const int k = dlg_combo("Pattern", sdf_pattern_row(), input.voxel_merge_pattern);
            if (k >= 0) input.voxel_merge_pattern = k;
        }
        key_hint("G");

        // How wide a hole the merge seals on a film model (an AI GLB). H steps through.
        dlg_label("Close holes", label_w, row_h);
        ImGui::SameLine(0.0f, 0.0f);
        {
            static const char* const kNames[3] = { "Normal", "More", "Most" };
            static const char* const kTips[3] = {
                "Film models: seal holes under about 2.5 grid cells. Solid sculpts ignore this",
                "Film models: seal holes under about 4 grid cells, a little softer in tight creases",
                "Film models: seal holes under about 5 grid cells, softer in tight creases, a little slower",
            };
            for (int i = 0; i < 3; i++) {
                if (i) ImGui::SameLine();
                if (dlg_toggle(kNames[i], input.voxel_merge_close_holes == i)) input.voxel_merge_close_holes = i;
                dlg_tip(kTips[i]);
            }
        }
        key_hint("H");

        // Snap the result back onto the source (finer-than-voxel detail survives). Same flag
        // as the burger menu's "Remesh keeps detail", which the plain remesher also reads;
        // here because it changes what a merge makes (user, 2026-12-04). K flips.
        dlg_label("Keep detail", label_w, row_h);
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::PushID(7200);
        if (dlg_toggle("On", input.remesh_keep_detail))   input.remesh_keep_detail = true;
        dlg_tip("Snap the result back onto your sculpt, so detail finer than a grid cell survives");
        ImGui::SameLine();
        if (dlg_toggle("Off", !input.remesh_keep_detail)) input.remesh_keep_detail = false;
        dlg_tip("Keep the raw grid surface: small forms and creases come out rounder");
        ImGui::PopID();
        key_hint("K");

        // Rings and Quality tune Patch Layout's quad pass only. Greyed out, a hover says why: ImGui skips
        // hovers on disabled items unless asked (AllowWhenDisabled), as Levels after does below.
        const bool pl_on = input.voxel_merge_pattern == (int)SdfPattern::PatchLayout;
        auto pl_tip = [&](const char* tip) {
            if (pl_on) { dlg_tip(tip); return; }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below,
                        "Only with the (Quads) Patch Layout pattern: pick it in Pattern above, or press G", nullptr);
        };

        // Patch Layout only: may the row counts buy 3/5 pole pairs on lopsided rings of patches
        // (sdf.cpp patch_layout_remesh)? Fewer poles vs evener quads. Q cycles. Greyed on tris.
        {
            const bool pl = input.voxel_merge_pattern == (int)SdfPattern::PatchLayout;
            dlg_label("Rings", label_w, row_h);
            ImGui::SameLine(0.0f, 0.0f);
            static const char* const kNames[3] = { "Fewest poles", "Balanced", "Even" };
            static const char* const kTips[3] = {
                "Quads keep one row count all the way round a ring of patches: fewest poles, but where a ring is wide in one place and narrow in another its quads stretch and shear",
                "Lopsided rings may take a pair of poles, priced high: fixes the worst bands for a few extra poles",
                "Lopsided rings take pole pairs readily: evenest quads, more poles, some on plain forms too",
            };
            if (!pl) ImGui::BeginDisabled();
            for (int i = 0; i < 3; i++) {
                if (i) ImGui::SameLine();
                ImGui::PushID(i + 7300);
                if (dlg_toggle(kNames[i], input.voxel_merge_quad_rings == i)) input.voxel_merge_quad_rings = i;
                pl_tip(kTips[i]);
                ImGui::PopID();
            }
            if (!pl) ImGui::EndDisabled();
        }
        key_hint("Q");

        // Patch Layout only: Quality High lays two size-fit passes, Fast one (sdf.cpp patch_layout_remesh).
        // The user's pick, never decided for them; remembered in the settings file. F flips.
        {
            const bool pl = input.voxel_merge_pattern == (int)SdfPattern::PatchLayout;
            dlg_label("Quality", label_w, row_h);
            ImGui::SameLine(0.0f, 0.0f);
            if (!pl) ImGui::BeginDisabled();
            ImGui::PushID(7400);
            if (dlg_toggle("High", !input.voxel_merge_quad_fast)) input.voxel_merge_quad_fast = false;
            pl_tip("Trades speed for quality: a second pass brings the quad count up to what the resolution asks for");
            ImGui::SameLine();
            if (dlg_toggle("Fast", input.voxel_merge_quad_fast)) input.voxel_merge_quad_fast = true;
            pl_tip("Trades quality for speed: one pass, clearly quicker on big meshes, a few percent fewer quads, sizes just as even");
            ImGui::PopID();
            if (!pl) ImGui::EndDisabled();
        }
        key_hint("F");

        // Then rebuild subdiv levels under the result (Off, 1..5); L steps. Greyed out on
        // Patch Layout: Rebuild levels remeshes L0 as triangles, so the quads would be lost
        // (levels on the patches = levels-on-quads-handoff.md). The pick is kept for tris.
        const bool quads = input.voxel_merge_pattern == (int)SdfPattern::PatchLayout;
        dlg_label("Levels after", label_w, row_h);
        ImGui::SameLine(0.0f, 0.0f);
        {
            static const char* const kLv[6] = { "Off", "1", "2", "3", "4", "5" };
            if (quads) ImGui::BeginDisabled();
            for (int i = 0; i < 6; i++) {
                if (i) ImGui::SameLine();
                ImGui::PushID(i + 7100);   // the toggles draw their label, so no ## suffix
                const bool on = quads ? i == 0 : input.voxel_merge_rebuild_levels == i;
                if (dlg_toggle(kLv[i], on) && !quads) input.voxel_merge_rebuild_levels = i;
                ImGui::PopID();
                if (quads) {
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                        tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below,
                                "Not with Patch Layout yet: the levels would be rebuilt as triangles and the quads lost", nullptr);
                } else {
                    dlg_tip(i == 0 ? "Keep the merge as one flat mesh"
                                   : "Then build this many subdiv levels under it, the top kept near the merge's triangle count");
                }
            }
            if (quads) ImGui::EndDisabled();
        }
        key_hint("L");

        // (The Quad flow dev knobs panel is gone, 2026-12-01: Quad flow runs the Crests preset;
        // CHISEL_QUAD_PRESET / CHISEL_FLOW_LINES and the single-knob env hooks still steer it.)

        // Density paint on the selection: offer the chained adaptive remesh.
        if (info.has_density) {
            dlg_label("Remesh after", label_w, row_h);
            ImGui::SameLine(0.0f, 0.0f);
            if (dlg_toggle(input.voxel_merge_adaptive ? "Adaptive: on" : "Adaptive: off",
                           input.voxel_merge_adaptive))
                press_dialog_key(GLFW_KEY_D);
            dlg_tip("Then remesh by your density paint");
            key_hint("D");
        }

        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        {   // The buttons centred under the settings, as in the other dialogs.
            const float sp = ImGui::GetStyle().ItemSpacing.x;
            float bw = dlg_button_w("Merge", "Y") + dlg_button_w("Mirror merge", "M")
                     + dlg_button_w("Cancel", "N") + 2.0f * sp;
            if (info.n_unselected > 0) {
                std::snprintf(line, sizeof line, "Subtract %d touching", info.n_unselected);
                bw += dlg_button_w(line, "-") + sp;
            }
            const float avail = ImGui::GetContentRegionAvail().x;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail - bw) * 0.5f));
        }
        if (dlg_button("##mgY", "Merge", "Y", true)) press_dialog_key(GLFW_KEY_Y);
        dlg_tip("Weld the selection into one watertight mesh");
        ImGui::SameLine();
        if (dlg_button("##mgM", "Mirror merge", "M", false)) press_dialog_key(GLFW_KEY_M);
        dlg_tip("Same, but symmetric: stays editable with X-mirror");
        if (info.n_unselected > 0) {
            ImGui::SameLine();
            std::snprintf(line, sizeof line, "Subtract %d touching", info.n_unselected);
            if (dlg_button("##mgSub", line, "-", false, true)) press_dialog_key(GLFW_KEY_MINUS);
            dlg_tip("Merge, then carve out the unselected meshes that touch it");
        }
        ImGui::SameLine();
        if (dlg_button("##mgN", "Cancel", "N", false)) press_dialog_key(GLFW_KEY_N);
        dlg_tip("Close, change nothing");
        end_dialog();
    }

    // ---- SDF merge: running (spans frames, so the bar really moves) ----
    if (begin_dialog("##dlgMergeRun", input.voxel_merge_in_progress, win_w, win_h)) {
        char line[48];
        std::snprintf(line, sizeof line, "%s  %d%%", input.voxel_merge_from_key ? "Remeshing..." : "SDF-remeshing...", (int)(info.merge_progress * 100.0f + 0.5f));
        dlg_title(line);
        dlg_bar(dlg_min_w(), info.merge_progress);
        end_dialog();
    }
}

// ---- Retopo mode's bar ------------------------------------------------------------

namespace {

// A slider in the skin's colours: a glass track, the filled part in the "on" tint, the
// value centred. Click or drag sets it by where the pointer sits (returns that 0..1,
// or -1); `wheel` gets the wheel's notches while hovered. `dead` draws it greyed and
// takes no input.
float retopo_slider(const char* id, float sw, float sh, float fill, const char* text, const char* tip,
                    TipSide side, float* wheel, bool dead) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(sw, sh));
    const bool hov = ImGui::IsItemHovered();
    const bool held = !dead && ImGui::IsItemActive(), lit = !dead && (held || hov);
    if (hov && !dead) ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);   // the wheel steps it, not the dock's scroll
    float t = -1.0f;
    if (held) t = std::max(0.0f, std::min(1.0f, (ImGui::GetIO().MousePos.x - p.x) / sw));
    *wheel = hov && !dead ? ImGui::GetIO().MouseWheel : 0.0f;
    const ImVec2 b(p.x + sw, p.y + sh);
    const float r = rad(6.0f);
    dl->AddRectFilled(p, b, IM_COL32(255, 255, 255, lit ? 26 : dead ? 6 : 14), r);
    if (fill > 0.0f && !dead)
        dl->AddRectFilled(p, ImVec2(p.x + sw * fill, b.y), kTint, r,
                          fill < 0.99f ? ImDrawFlags_RoundCornersLeft : ImDrawFlags_None);
    dl->AddRect(p, b, lit ? kAccent : kBorder, r, 0, g_dos ? 2.0f : 1.0f);
    const ImVec2 ts = text_size(UiFont::SansSemibold, 12.0f, text);
    text_at(dl, UiFont::SansSemibold, 12.0f, ImVec2(p.x + (sw - ts.x) * 0.5f, p.y + (sh - ts.y) * 0.5f),
            dead ? kMuted : kText, text);
    if (hov) tooltip(p, b, side, tip, nullptr);
    return t;
}

// Size / rings / density, stacked. They show and set the selection's values (its
// first stroke's), and a change rebuilds at once; only the setting that moved is
// written, so a multi-selection keeps its other differences. The next stroke's
// settings live in the tool dock, not here. An edited (frozen) selection greys them out.
void retopo_sliders(InputState& input, RetopoState& st, float sh, float sgap, float sw, TipSide side) {
    const RetopoStroke* sel = st.first_selected();
    if (!sel) return;
    const bool dead = sel->frozen;
    int rings = sel->rings;
    float density = sel->density, width = sel->width;
    const int rings0 = rings;
    const float density0 = density, width0 = width;
    const char* who = dead ? "It's geometry now: the sliders don't reach it" : nullptr;
    char tip[3][96];
    std::snprintf(tip[0], sizeof tip[0], "%s", who ? who : "Band size, as drawn x this (wheel steps it)");
    std::snprintf(tip[1], sizeof tip[1], "%s", who ? who : "Quads across the band (wheel steps it)");
    std::snprintf(tip[2], sizeof tip[2], "%s", who ? who : "Quads along the band: 1x = about square (wheel steps it)");

    // Size, Rings, Density: the tool dock's order.
    ImGui::BeginGroup();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, sgap));
    char txt[24];
    float wh, t;
    std::snprintf(txt, sizeof txt, "Size: %.1fx", width);
    t = retopo_slider("##size", sw, sh, (width - 0.1f) / 1.9f, txt, tip[0], side, &wh, dead);
    if (t >= 0.0f) width = 0.1f + std::round(t * 19.0f) / 10.0f;
    if (wh != 0.0f) width = std::max(0.1f, std::min(2.0f, width + (wh > 0.0f ? 0.1f : -0.1f)));
    width = std::round(width * 10.0f) / 10.0f;

    std::snprintf(txt, sizeof txt, "Rings: %d", rings);
    t = retopo_slider("##rings", sw, sh, (float)(rings - 1) / 7.0f, txt, tip[1], side, &wh, dead);
    if (t >= 0.0f) rings = 1 + (int)std::lround(t * 7.0f);
    if (wh != 0.0f) rings = std::max(1, std::min(8, rings + (wh > 0.0f ? 1 : -1)));

    std::snprintf(txt, sizeof txt, "Density: %.1fx", density);
    t = retopo_slider("##density", sw, sh, (density - 0.1f) / 1.9f, txt, tip[2], side, &wh, dead);
    if (t >= 0.0f) density = 0.1f + std::round(t * 19.0f) / 10.0f;
    if (wh != 0.0f) density = std::max(0.1f, std::min(2.0f, density + (wh > 0.0f ? 0.1f : -0.1f)));
    density = std::round(density * 10.0f) / 10.0f;
    ImGui::PopStyleVar();
    ImGui::EndGroup();

    if (dead || (rings == rings0 && density == density0 && width == width0)) return;
    st.checkpoint(1);   // a whole drag is one undo step
    for (RetopoStroke& s : st.strokes) {
        if (!s.selected || s.frozen) continue;
        if (rings != rings0) s.rings = rings;
        if (density != density0) s.density = density;
        if (width != width0) s.width = width;
    }
    input.retopo_build_requested = true;
    input.retopo_build_quiet = true;
}

}  // namespace

// A free dock (placed once, then the user's to drag) must still follow the app window's
// right edge when that window changes size: on the web, windowed -> fullscreen left the
// Meshes dock mid-screen, far from the bar it started under. Call inside Begin; a dock
// sitting in the left half keeps its x instead.
static void dock_follow_right_edge(int& last_w, int win_w) {
    if (last_w > 0 && win_w != last_w) {
        const ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
        if (p.x + sz.x * 0.5f > (float)last_w * 0.5f)
            ImGui::SetWindowPos(ImVec2(p.x + (float)(win_w - last_w), p.y));
    }
    last_w = win_w;
}

// Sculpt / Select modes' "Meshes" dock, the paint and polygon layer lists' sibling: one
// row per mesh, newest on top (eye / name / trash), the one being worked on outlined.
// Click makes a mesh the active one (showing it if it was hidden), Ctrl+click adds it to
// or takes it out of the selection (the SDF merge takes those), Shift+click selects from the
// active one to it, double-click renames. Its outline breathes. A mesh carrying a
// retopo says "hi + lo": the low-poly lives with the sculpt it was made on. Deleting a
// mesh can't be undone, so its trash takes two clicks. The title folds it away.
void draw_mesh_layers_dock(InputState& input, MeshLayerRow* rows, int n, int win_w, int win_h) {
    const float bh = 30.0f, gap = 6.0f;
    const float row_h = 46.0f, kIn = 5.0f;
    const float w = g_dos ? 300.0f : 250.0f;   // content width; the window hugs it
    const float top = g_cmd_bottom + 12.0f;
    const float bottom = (g_status_top > top ? g_status_top : (float)win_h - kEdge) - 12.0f;
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_AlwaysAutoResize;
    ImGui::SetNextWindowPos(ImVec2((float)win_w - kEdge, top), ImGuiCond_FirstUseEver, ImVec2(1.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    if (!ImGui::Begin("##MeshDock", nullptr, flags)) { end_panel(); return; }
    window_panel(14.0f);
    input.mesh_dock_hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
    static int mesh_dock_w = 0;
    dock_follow_right_edge(mesh_dock_w, win_w);
    {   // A shrinking app window must not strand it off screen.
        const ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
        const ImVec2 c(std::max(0.0f, std::min(p.x, (float)win_w - sz.x)),
                       std::max(0.0f, std::min(p.y, (float)win_h - sz.y)));
        if (c.x != p.x || c.y != p.y) ImGui::SetWindowPos(c);
    }
    BtnOpts o;
    o.look = Look::Bar; o.side = TipSide::Left; o.icon_px = 18.0f;

    {   // Title, as the paint layers window's: the triangle folds the list away, the rest
        // of the bar is no widget at all, so a drag on it moves the dock (ImGui's own
        // window move, the same as grabbing its edge).
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const float th = 18.0f, tw = 18.0f;
        ImGui::InvisibleButton("##fold", ImVec2(tw, th));
        const bool fold_hover = ImGui::IsItemHovered();
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) input.mesh_dock_folded = !input.mesh_dock_folded;
        if (fold_hover)
            tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                    input.mesh_dock_folded ? "Show the mesh list" : "Fold the mesh list away", nullptr);
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::Dummy(ImVec2(w - tw, th));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImU32 tc = fold_hover ? kText : kMuted;
        const ImVec2 c(p.x + tw * 0.5f - 2.0f, p.y + th * 0.5f);
        if (input.mesh_dock_folded)   // pointing right: folded
            dl->AddTriangleFilled(ImVec2(c.x - 3.0f, c.y - 5.0f), ImVec2(c.x + 4.0f, c.y), ImVec2(c.x - 3.0f, c.y + 5.0f), tc);
        else                          // pointing down: open
            dl->AddTriangleFilled(ImVec2(c.x - 5.0f, c.y - 3.0f), ImVec2(c.x + 5.0f, c.y - 3.0f), ImVec2(c.x, c.y + 4.0f), tc);
        text_at(dl, UiFont::SansSemibold, 13.0f, ImVec2(p.x + tw, p.y), kText, "Meshes");
        char cnt[24];
        std::snprintf(cnt, sizeof cnt, "%d", n);
        const ImVec2 cs = text_size(UiFont::Mono, 12.0f, cnt);
        text_at(dl, UiFont::Mono, 12.0f, ImVec2(p.x + w - cs.x, p.y + 2.0f), kMuted, cnt);
    }
    if (input.mesh_dock_folded) { end_panel(); return; }

    static uint32_t rename_id = 0;
    static bool rename_focus = false;
    static char rename_buf[64];
    static uint32_t menu_id = 0;    // the row whose right-click menu is up
    static bool menu_open = false;  // set by the right-click, opened after the list
    static bool menu_cut = false, menu_copy = false;
    static char menu_name[64];
    static uint32_t arm_id = 0;     // a trash clicked once: the next click on it deletes
    static double arm_t = 0.0;
    if (arm_id && ImGui::GetTime() - arm_t > 3.0) arm_id = 0;
    if (arm_id) input.wake_requested = true;   // frames keep coming so it disarms on time

    // The list scrolls once it would run past the status panel.
    const float list_h = std::max(row_h, std::min((float)n * (row_h + gap), bottom - ImGui::GetCursorScreenPos().y - 10.0f));
    ImGui::BeginChild("##meshList", ImVec2(w, list_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float row_w = w - (ImGui::GetScrollMaxY() > 0.0f ? ImGui::GetStyle().ScrollbarSize + 2.0f : 0.0f);
    const float ioff = (row_h - bh) * 0.5f;
    for (int i = n - 1; i >= 0; i--) {
        MeshLayerRow& r = rows[i];
        ImGui::PushID((int)r.id);
        const ImVec2 r0 = ImGui::GetCursorScreenPos();
        const ImVec2 r1(r0.x + row_w, r0.y + row_h);
        const float lx = ImGui::GetCursorPosX(), ly = ImGui::GetCursorPosY();
        ImGui::BeginGroup();
        ImGui::SetCursorPos(ImVec2(lx + kIn, ly + ioff));
        // The eye. The active mesh's is always open, and no button: hiding it would be sculpting
        // blind.
        o.on = false;
        if (r.active) {
            const ImVec2 p = ImGui::GetCursorScreenPos(), c(p.x + bh * 0.5f, p.y + bh * 0.5f);
            ImGui::InvisibleButton("vis", ImVec2(bh, bh));
            if (ImGui::IsItemHovered())
                tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                        "The mesh you're working on always shows", nullptr);
            if (g_dos) draw_pixel_icon(dl, Icon::ViewPaintShow, c, 2.0f, cga::white);
            else       draw_icon(dl, Icon::ViewPaintShow, c, 20.0f, g_y2k ? kText : IM_COL32_WHITE, 2.5f);
        } else {
            o.tip = *r.visible ? "Hide it" : "Show it";
            // Open and crossed-out are nearly the same drawing at this size, so brightness and
            // weight tell them apart: open is bold and white, hidden thin and faded.
            const BtnOpts plain = o;
            if (*r.visible) {
                if (!g_dos && !g_y2k) o.icol = IM_COL32_WHITE;
                o.stroke = 2.5f;
                o.icon_px = 20.0f;
            } else {
                o.icol = g_dos ? kDim : with_alpha(kMuted, 0.5f);
            }
            if (icon_button("vis", *r.visible ? Icon::ViewPaintShow : Icon::ViewPaintHide, bh, o)) {
                *r.visible = !*r.visible;
                input.mesh_layers_changed = true;
            }
            o = plain;
        }
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::SetCursorPosY(ly);
        const float name_w = row_w - 2.0f * bh - 8.0f - 2.0f * kIn;
        if (rename_id == r.id) {
            // Enter or clicking away keeps it, Esc drops it, empty keeps the old name.
            if (rename_focus) { ImGui::SetKeyboardFocusHere(); rename_focus = false; }
            ImGui::SetNextItemWidth(name_w);
            ImGui::SetCursorPosY(ly + (row_h - ImGui::GetFrameHeight()) * 0.5f);
            ImGui::InputText("##rename", rename_buf, sizeof(rename_buf), ImGuiInputTextFlags_AutoSelectAll);
            if (ImGui::IsItemDeactivated()) {
                if (!ImGui::IsKeyPressed(ImGuiKey_Escape) && rename_buf[0]) {
                    input.mesh_layer_rename = r.id;   // via Scene::rename_entity, for undo
                    std::snprintf(input.mesh_layer_rename_to, sizeof input.mesh_layer_rename_to, "%s", rename_buf);
                }
                rename_id = 0;
            }
        } else {
            const ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##name", ImVec2(name_w, row_h));
            if (ImGui::IsItemHovered())
                dl->AddRectFilled(ImVec2(p.x, p.y + ioff), ImVec2(p.x + name_w, p.y + ioff + bh),
                                  IM_COL32(255, 255, 255, 14), rad(6.0f));
            // Name over a grey footnote (size, level, its low-poly), centred as a block.
            char foot[64], tris[16];
            if (r.tris >= 1000000) std::snprintf(tris, sizeof tris, "%.1fM", r.tris / 1e6);
            else if (r.tris >= 1000) std::snprintf(tris, sizeof tris, "%.1fk", r.tris / 1e3);
            else std::snprintf(tris, sizeof tris, "%u", r.tris);
            if (r.lo_faces) std::snprintf(foot, sizeof foot, "%s tris | L%d | lo %u", tris, r.level, r.lo_faces);
            else            std::snprintf(foot, sizeof foot, "%s tris | L%d", tris, r.level);
            const UiFont nf = r.active ? UiFont::SansSemibold : UiFont::Sans;
            const ImVec2 ts = text_size(nf, 13.0f, r.shown);
            const ImVec2 fs = text_size(UiFont::Mono, 12.0f, foot);
            const float name_y = p.y + (row_h - ts.y - 5.0f - fs.y) * 0.5f;
            char tag[24];
            if (r.parts) std::snprintf(tag, sizeof tag, "%s %u part%s", r.open ? "-" : "+", r.parts, r.parts == 1 ? "" : "s");
            else         std::snprintf(tag, sizeof tag, "%s", r.cut ? "cut" : r.copy ? "linked" : r.lo_faces ? "hi + lo" : "");
            const char* kind = tag;
            const float tab = r.under ? 20.0f : 6.0f;
            const ImVec2 ks = text_size(UiFont::Mono, 11.0f, kind);
            dl->PushClipRect(p, ImVec2(p.x + name_w - ks.x - 10.0f, p.y + row_h), true);
            text_at(dl, nf, 13.0f, ImVec2(p.x + tab, name_y), *r.visible ? kText : kMuted, r.shown);
            dl->PopClipRect();
            if (kind[0])
                text_at(dl, UiFont::Mono, 11.0f, ImVec2(p.x + name_w - ks.x - 6.0f, name_y + (ts.y - ks.y) * 0.5f),
                        r.cut ? kAlert : r.parts ? kText : kMuted, kind);
            text_at(dl, UiFont::Mono, 12.0f, ImVec2(p.x + tab, name_y + ts.y + 5.0f), kMuted, foot);
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && r.parts && ImGui::GetIO().MousePos.x > p.x + name_w - ks.x - 12.0f) {
                input.mesh_dock_fold = r.id;   // on the "+ 12 parts" tag
            } else if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                input.mesh_layer_pick = r.id;
                input.mesh_layer_pick_range = ImGui::GetIO().KeyShift;
                input.mesh_layer_pick_add = ImGui::GetIO().KeyCtrl && !input.mesh_layer_pick_range;
                if (!input.mesh_layer_pick_add && !input.mesh_layer_pick_range && !*r.visible) {   // picking a hidden one shows it
                    *r.visible = true;
                    input.mesh_layers_changed = true;
                }
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                menu_id = r.id;
                menu_cut = r.cut;
                menu_copy = r.copy;
                menu_open = true;
                std::snprintf(menu_name, sizeof menu_name, "%s", r.shown);
            }
            if (ImGui::IsItemHovered()) {
                // Not with Ctrl / Shift held: two quick selection clicks aren't a rename.
                if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)
                    && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift) {
                    rename_id = r.id;
                    rename_focus = true;
                    std::snprintf(rename_buf, sizeof(rename_buf), "%s", r.shown);
                }
                tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                        "Click works on it, Ctrl+click adds it or takes it out, Shift+click selects from the "
                        "active one to here, Ctrl+A selects all or none, double-click renames, right-click copies / pastes", nullptr);
            }
        }
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::SetCursorPosY(ly + ioff);
        const bool armed = arm_id == r.id;
        o.enabled = n > 1;
        o.tip = n <= 1 ? "The only mesh stays" : armed ? "Click again to delete it (no undo)" : "Delete this mesh";
        o.icol = armed ? kAlert : 0;
        if (icon_button("del", Icon::UiTrash, bh, o)) {
            if (armed) { input.mesh_layer_delete = r.id; arm_id = 0; }
            else       { arm_id = r.id; arm_t = ImGui::GetTime(); }
        }
        o.icol = 0; o.enabled = true;
        ImGui::EndGroup();
        if (r.active)        ui_skin_active_row(input, dl, r0, r1, 9.0f);
        else if (r.selected) dl->AddRect(r0, r1, with_alpha(kAccent, 0.45f), rad(9.0f), 0, 1.5f);
        else if (armed)      dl->AddRect(r0, r1, kAlert, rad(9.0f), 0, 1.5f);
        ImGui::SetCursorScreenPos(ImVec2(r0.x, r1.y + gap));
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(0.0f, 0.0f));
    ImGui::EndChild();

    // A row's right-click menu, at the pointer: Copy takes a snapshot of that mesh, Paste
    // adds the snapshot as a new mesh on top of where its source was, Duplicate is both.
    // app_idle does the work at the next idle frame; a click anywhere else closes it.
    if (menu_open) {
        menu_open = false;
        ImGui::SetNextWindowPos(ImGui::GetIO().MousePos, ImGuiCond_Always);
        ImGui::OpenPopup("##meshRowMenu");
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 6.0f));
    if (ImGui::BeginPopup("##meshRowMenu", ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings)) {
        window_panel(12.0f);
        label_item(UiFont::SansSemibold, 13.0f, kText, menu_name, 0.0f, 20.0f);
        const bool held = input.mesh_clip_name[0] != 0;
        if (chip("Copy", false, bh)) {
            input.mesh_layer_copy = menu_id;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (chip("Paste", false, bh, held)) {
            input.mesh_layer_paste = true;
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsItemHovered())
            tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below,
                    held ? "Adds the copied mesh as a new one, where it was copied from"
                         : "Nothing copied yet", nullptr);
        ImGui::SameLine();
        if (chip("Duplicate", false, bh)) {
            input.mesh_layer_copy = menu_id;
            input.mesh_layer_paste = true;
            ImGui::CloseCurrentPopup();
        }
        if (chip("Cut", menu_cut, bh)) {
            input.mesh_layer_cut = menu_id;
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsItemHovered())
            tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below,
                    "On: J carves this out of the meshes it reaches, selected or not. Hide it to leave it out", nullptr);
        ImGui::SameLine();
        if (chip("Linked copy", false, bh)) {
            input.mesh_layer_instance = menu_id;
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsItemHovered())
            tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below,
                    "One more that shares this mesh's memory, for parts you repeat. Sculpt, paint or retopo one and it "
                    "becomes its own mesh; the others stay as they are", nullptr);
        if (menu_copy) {
            char sw[64];
            std::snprintf(sw, sizeof sw, "Swap for %s", kit_library().part(input.insert_part).name.c_str());
            if (chip(sw, false, bh)) { input.mesh_layer_swap = menu_id; ImGui::CloseCurrentPopup(); }
            if (ImGui::IsItemHovered())
                tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below,
                        "The part picked in Insert takes its place, same spot, turn and size. With it selected, every selected "
                        "linked copy", nullptr);
            ImGui::SameLine();
        }
        if (chip("Add to kit", false, bh)) { input.mesh_layer_keep = menu_id; ImGui::CloseCurrentPopup(); }
        if (ImGui::IsItemHovered())
            tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below,
                    "Keeps it in My parts, to place with Insert in any project. It stands on its underside", nullptr);
        if (held) {
            char clip[96];
            std::snprintf(clip, sizeof clip, "Copied: %s", input.mesh_clip_name);
            label_item(UiFont::Mono, 11.0f, kMuted, clip, 0.0f, 16.0f);
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    end_panel();
}

void draw_pose_menu(InputState& input) {
    if (input.pose_menu_request) {
        input.pose_menu_request = false;
        ImGui::SetNextWindowPos(ImGui::GetIO().MousePos, ImGuiCond_Always);
        ImGui::OpenPopup("##poseMenu");
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 6.0f));
    if (ImGui::BeginPopup("##poseMenu", ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings)) {
        window_panel(12.0f);
        if (chip("Delete", false, 30.0f)) {
            input.pose_delete_key = true;   // the Delete key's own path (main.cpp)
            ImGui::CloseCurrentPopup();
        }
        if (!input.pose_brush_on() || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
}

// The export button of retopo's and UV mode's docks: the one way out, one size.
static const float kExportBtn = 40.0f, kExportIcon = 25.0f;

// Retopo mode's "Polygon Layers" dock, the Meshes dock's sibling: one row per mesh, newest
// on top, saying what its low-poly has, with the mesh's own eye (the Meshes dock's). A click
// works on that mesh; the one being worked on is outlined and has a second button at the
// right end, for its whole low-poly. Islands have no rows: they're
// picked, set (Size / Rings / Density) and deleted on the model. The next stroke's settings
// are in the tool dock. Build, undo, view toggles, Export and the readout close it. Built from
// the skin's own parts, so it wears the live skin.
void draw_retopo_dock(InputState& input, RetopoState& st, UvMeshRow* rows, int n_rows, int win_w, int win_h) {
    st.refresh_hidden();   // eyes, deletes, undo: whatever changed since last frame
    const float bh = 30.0f, gap = 6.0f;
    const float row_h = 46.0f, kIn = 5.0f;   // a row, and its content's inset from the row outline
    // Wide enough for the 12 px footnote under a row's name; the status panel's is 236.
    const float min_w = (g_dos ? 320.0f : 260.0f) + 20.0f;
    const float top = g_cmd_bottom + 12.0f;
    const float bottom = (g_status_top > top ? g_status_top : (float)win_h - kEdge) - 12.0f;
    // Its own window, unlike the fixed docks: drag the title (or any empty part) to move
    // it, an edge or corner to resize it, and the list fills the height. It starts under
    // the command bar on the right and is kept on screen.
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::SetNextWindowPos(ImVec2((float)win_w - kEdge, top), ImGuiCond_FirstUseEver, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(min_w, std::max(320.0f, std::min(560.0f, bottom - top))),
                             ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(min_w, 260.0f), ImVec2((float)win_w, (float)win_h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    // The skin paints the panel itself; the stock corner grip only shows while in use.
    ImGui::PushStyleColor(ImGuiCol_ResizeGrip, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ResizeGripHovered, with_alpha(kAccent, 0.6f));
    ImGui::PushStyleColor(ImGuiCol_ResizeGripActive, kAccent);
    const bool shown = ImGui::Begin("##RetopoDock", nullptr, flags);
    ImGui::PopStyleColor(3);
    if (!shown) { end_panel(); return; }
    window_panel(14.0f);
    static int retopo_dock_w = 0;
    dock_follow_right_edge(retopo_dock_w, win_w);
    {   // A shrinking app window must not strand it off screen.
        const ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
        const ImVec2 c(std::max(0.0f, std::min(p.x, (float)win_w - sz.x)),
                       std::max(0.0f, std::min(p.y, (float)win_h - sz.y)));
        if (c.x != p.x || c.y != p.y) ImGui::SetWindowPos(c);
    }
    const float w = ImGui::GetContentRegionAvail().x;
    BtnOpts o;
    o.look = Look::Bar; o.side = TipSide::Left; o.icon_px = 18.0f;

    const ImU32 donut_col = g_dos ? cga::light_cyan : IM_COL32(0x8C, 0xE3, 0xEE, 255);
    const ImU32 strip_col = kBrush;
    const float sh = std::round(bh * 0.7f), sgap = 3.0f;
    label_item(UiFont::SansSemibold, 13.0f, kText, "Polygon Layers", w, 18.0f);
    // The list takes whatever height the footer leaves. The footer's height is last
    // frame's measurement (it changes when the next-stroke sliders come and go).
    static float foot_h = 0.0f;
    if (foot_h <= 0.0f) foot_h = 16.0f + sh * 3.0f + sgap * 2.0f + 7.0f + bh * 2.0f + 18.0f + gap * 6.0f;
    const float list_h = std::max(row_h, ImGui::GetContentRegionAvail().y - foot_h);
    ImGui::BeginChild("##retopoList", ImVec2(w, list_h), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float row_w = w - (ImGui::GetScrollMaxY() > 0.0f ? ImGui::GetStyle().ScrollbarSize + 2.0f : 0.0f);
    const float ioff = (row_h - bh) * 0.5f;   // the eye sits centred in the row
    for (int i = n_rows - 1; i >= 0; i--) {
        const UvMeshRow& m = rows[i];
        RetopoState& t = *m.st;
        ImGui::PushID((int)m.id);
        const ImVec2 r0 = ImGui::GetCursorScreenPos(), r1(r0.x + row_w, r0.y + row_h);
        const float lx = ImGui::GetCursorPosX(), ly = ImGui::GetCursorPosY();
        // The eye: the mesh itself, the active one too. Its low-poly stays.
        const bool eye = !m.visible || *m.visible;
        ImGui::SetCursorPos(ImVec2(lx + kIn, ly + ioff));
        o.on = false;
        o.tip = m.active ? (eye ? "Hide the mesh, its low-poly stays" : "Show the mesh")
                         : (eye ? "Hide it" : "Show it");
        o.icol = eye ? 0 : kMuted;
        if (icon_button("mesh", eye ? Icon::ViewPaintShow : Icon::ViewPaintHide, bh, o) && m.visible) {
            *m.visible = !eye;
            input.mesh_layers_changed = true;
        }
        o.icol = 0;
        // The low-poly's own, on the active mesh only (no other mesh's is drawn). An older
        // file can bring hidden parts: they count as hidden, so one click shows them all.
        if (m.active) {
            bool shown_all = true;
            for (const RetopoStroke& k : t.strokes) shown_all = shown_all && k.visible;
            ImGui::SetCursorPos(ImVec2(lx + row_w - kIn - bh, ly + ioff));
            o.enabled = !t.strokes.empty();
            o.tip = shown_all ? "Hide its low-poly on the model" : "Show its low-poly on the model";
            o.icol = shown_all ? 0 : kMuted;
            if (icon_button("vis", Icon::ModeRetopo, bh, o)) {
                for (RetopoStroke& k : t.strokes) k.visible = !shown_all;
                t.refresh_hidden();
            }
            o.icol = 0; o.enabled = true;
        }
        const float name_x = kIn + bh + 4.0f, name_w = row_w - name_x - kIn - (m.active ? bh + 4.0f : 0.0f);
        ImGui::SetCursorPos(ImVec2(lx + name_x, ly));
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##name", ImVec2(name_w, row_h));
        const bool hov = ImGui::IsItemHovered();
        if (hov)
            dl->AddRectFilled(ImVec2(p.x, p.y + ioff), ImVec2(p.x + name_w, p.y + ioff + bh),
                              IM_COL32(255, 255, 255, 14), rad(6.0f));
        // Name over a grey footnote, centred as a block, as in the Meshes dock.
        char foot[64];
        if (t.strokes.empty()) std::snprintf(foot, sizeof foot, "no low-poly yet");
        else std::snprintf(foot, sizeof foot, "%u faces", t.built ? t.result.face_count() : 0u);
        const UiFont nf = m.active ? UiFont::SansSemibold : UiFont::Sans;
        const ImVec2 ts = text_size(nf, 13.0f, m.shown), fs = text_size(UiFont::Mono, 12.0f, foot);
        const float name_y = p.y + (row_h - ts.y - 5.0f - fs.y) * 0.5f;
        dl->PushClipRect(p, ImVec2(p.x + name_w, p.y + row_h), true);
        text_at(dl, nf, 13.0f, ImVec2(p.x + 6.0f, name_y), eye ? kText : kMuted, m.shown);
        text_at(dl, UiFont::Mono, 12.0f, ImVec2(p.x + 6.0f, name_y + ts.y + 5.0f), kMuted, foot);
        dl->PopClipRect();
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && (!m.active || ImGui::GetIO().KeyCtrl)) {
            input.mesh_layer_pick = m.id;
            input.mesh_layer_pick_add = ImGui::GetIO().KeyCtrl;
            if (!input.mesh_layer_pick_add && !eye) {   // picking a hidden one shows it, as in the Meshes dock
                *m.visible = true;
                input.mesh_layers_changed = true;
            }
        }
        if (hov)
            tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                    m.active ? "The mesh you're working on. Right-click quads on the model to delete them, or a strip just drawn for its settings"
                             : "Click works on it, Ctrl+click adds it or takes it out", nullptr);
        if (m.active)        ui_skin_active_row(input, dl, r0, r1, 9.0f);
        else if (m.selected) dl->AddRect(r0, r1, with_alpha(kAccent, 0.45f), rad(9.0f), 0, 1.5f);
        ImGui::SetCursorScreenPos(ImVec2(r0.x, r1.y + gap));
        ImGui::PopID();
    }
    if (st.strokes.empty()) {
        label_item(UiFont::Sans, 12.0f, kMuted, "Sketch on the model:", 0.0f, 16.0f);
        label_item(UiFont::Sans, 12.0f, kMuted, "a closed ring is a donut,", 0.0f, 16.0f);
        label_item(UiFont::Sans, 12.0f, kMuted, "an open line a strip", 0.0f, 16.0f);
    }
    ImGui::Dummy(ImVec2(0.0f, 0.0f));   // the cursor moves above count as the list's extent
    ImGui::EndChild();

    const float fy0 = ImGui::GetCursorPosY();
    hdivider(w, 0.0f, kDivider, 7.0f);
    const float x0 = ImGui::GetCursorPosX();
    if (chip("Build", false, bh)) input.retopo_build_requested = true;
    if (ImGui::IsItemHovered()) tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                                        "Turn the strokes into quads", input.key_label(KeyAction::RETOPO_BUILD));
    ImGui::SameLine(0.0f, 4.0f);
    if (chip("Clear", false, bh)) st.clear_all();
    if (ImGui::IsItemHovered()) tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                                        "Remove this mesh's whole low-poly (Ctrl+Z brings it back)", nullptr);
    ImGui::SameLine(0.0f, 4.0f);
    // Holes: green = an even count of sides (fills with quads), amber = odd.
    int holes = 0, holes_odd = 0;
    for (uint32_t r = 0; r < st.result.rim_count(); r++)
        if (st.result.rim_hole[r]) { holes++; holes_odd += (st.result.rim_off[r + 1] - st.result.rim_off[r]) % 2; }
    if (chip("Fill", false, bh, st.built && (holes > 0 || !st.loop_edges.empty()))) input.retopo_fill_requested = true;
    if (ImGui::IsItemHovered())
        tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                !st.loop_edges.empty() ? "Fill the picked outline loops with quads"
                                       : "Fill every green hole with quads (double-click an outline to fill just that)",
                input.key_label(KeyAction::RETOPO_FILL));
    ImGui::SameLine();
    ImGui::SetCursorPosX(x0 + w - bh);
    o.on = false; o.tip = "Undo"; o.key = input.key_label(KeyAction::UNDO);
    o.enabled = !st.undo_stack.empty();
    if (icon_button("rUndo", Icon::CmdUndo, bh, o)) st.undo();   // a sculpt it brings back: app_twins_frame
    o.key = nullptr; o.enabled = true;

    const float export_y = ImGui::GetCursorPosY();   // the Export button's top, drawn below
    if (chip("Strokes", st.show_strokes, bh)) st.show_strokes = !st.show_strokes;
    ImGui::SameLine(0.0f, 4.0f);
    if (chip("Wire", st.show_result, bh)) st.show_result = !st.show_result;

    // Symmetrize asks which half is the base first: the button can't know which one the
    // user got right.
    if (chip("Symmetrize", false, bh)) {
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 4.0f));
        ImGui::OpenPopup("##retopoSym");
    }
    if (ImGui::IsItemHovered())
        tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                "Keep one half, rebuild the other as its mirror image. A separate left and right (arms, eyes) can take the sculpt along", nullptr);
    if (!st.result.mouth.empty()) {   // beside Symmetrize while it clears the Export button, else a row of its own
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::GetCursorPosX() + text_size(UiFont::Sans, 13.0f, "Mouth tint").x + 24.0f > x0 + w - kExportBtn * g_k - 4.0f)
            ImGui::NewLine();
        if (chip("Mouth tint", st.mouth_tint, bh)) st.mouth_tint = !st.mouth_tint;
        if (ImGui::IsItemHovered())
            tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                    st.mouth_tint ? "Take the violet off the mouth: just its quads, like the rest. It's back while you work on the mouth"
                                  : "Show the mouth in violet", nullptr);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 6.0f));
    if (ImGui::BeginPopup("##retopoSym", ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings)) {
        window_panel(12.0f);
        input.retopo_sym_open = true;   // app_twins_frame says whether the sculpt is a pair
        const bool twins = input.retopo_sym_twins && input.retopo_sym_sculpt, can = st.built || twins;
        if (input.retopo_sym_twins) {
            if (chip("The sculpt too", input.retopo_sym_sculpt, bh)) input.retopo_sym_sculpt = !input.retopo_sym_sculpt;
            if (ImGui::IsItemHovered())
                tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                        "Copy the whole limb over: sculpt, paint and low-poly, and set the pair back round the middle", nullptr);
            ImGui::SameLine(0.0f, 6.0f);
        }
        if (chip("Then bake", input.retopo_sym_bake && st.built, bh, st.built)) input.retopo_sym_bake = !input.retopo_sym_bake;
        if (ImGui::IsItemHovered())
            tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                    st.built ? "Go on to UV mode, lay the UVs out and bake both halves" : "Build a low-poly first", nullptr);
        label_item(UiFont::SansSemibold, 13.0f, kText, "Keep which half?", 0.0f, 20.0f);
        if (chip("+X  (right)", false, bh, can)) { input.retopo_symmetrize_request = 1; ImGui::CloseCurrentPopup(); }
        ImGui::SameLine(0.0f, 6.0f);
        if (chip("-X  (left)", false, bh, can)) { input.retopo_symmetrize_request = -1; ImGui::CloseCurrentPopup(); }
        label_item(UiFont::Sans, 12.0f, kMuted, can ? "Seen from the front \xC2\xB7 the other half is replaced" : "Build a low-poly first", 0.0f, 18.0f);
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);

    char ro[96];
    if (st.built && holes_odd)
        std::snprintf(ro, sizeof ro, "%u faces \xC2\xB7 %d hole%s (%d odd)%s", st.result.face_count(), holes,
                      holes == 1 ? "" : "s", holes_odd, input.mirror_x ? " \xC2\xB7 mirror X" : "");
    else if (st.built && holes)
        std::snprintf(ro, sizeof ro, "%u faces \xC2\xB7 %d hole%s%s", st.result.face_count(), holes,
                      holes == 1 ? "" : "s", input.mirror_x ? " \xC2\xB7 mirror X" : "");
    else if (st.built) std::snprintf(ro, sizeof ro, "%u faces%s", st.result.face_count(), input.mirror_x ? " \xC2\xB7 mirror X" : "");
    else          std::snprintf(ro, sizeof ro, "%s", input.mirror_x ? "not built \xC2\xB7 mirror X" : "not built");
    label_item(UiFont::Mono, 12.0f, kMuted, ro, 0.0f, 18.0f);
    foot_h = ImGui::GetCursorPosY() - fy0;
    // Export, UV mode's big button again: taller than its row, so it's placed by hand
    // beside Strokes and Symmetrize instead of pushing them apart.
    {
        const float after_y = ImGui::GetCursorPosY();
        ImGui::SetCursorPos(ImVec2(x0 + w - kExportBtn * g_k, export_y));
        BtnOpts eo;
        eo.look = Look::Bar; eo.side = TipSide::Left; eo.icon_px = kExportIcon;
        eo.icol = IM_COL32(245, 247, 252, 255);
        eo.enabled = st.built;
        eo.tip = st.built ? "Export model and textures: the low-poly as GLB, OBJ or STL, and its maps" : "Build first";
        if (icon_button("rExport", Icon::CmdExport, kExportBtn, eo)) input.retopo_export_requested = true;
        ImGui::SetCursorPosY(after_y);
        ImGui::Dummy(ImVec2(0.0f, 0.0f));   // ImGui wants an item after a cursor move, or it complains
    }

    // Right-click menu on the quads (retopo_frame asks): the strip just drawn has its three
    // sliders and Delete, anything else Delete for all it's joined to. A click elsewhere closes it.
    auto delete_piece_chip = [&] {
        if (chip("Delete piece", false, bh)) { retopo_delete_piece(st, st.clip_face, input.mirror_x); ImGui::CloseCurrentPopup(); }
        if (ImGui::IsItemHovered())
            tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                    "These quads and every one joined to them (Ctrl+Z brings them back)", nullptr);
    };
    if (input.retopo_menu_request) {
        input.retopo_menu_request = false;
        ImGui::SetNextWindowPos(ImGui::GetIO().MousePos, ImGuiCond_Always);
        ImGui::OpenPopup("##retopoMenu");
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 6.0f));
    if (ImGui::BeginPopup("##retopoMenu", ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings)) {
        window_panel(12.0f);
        const bool loop = st.built && !st.menu_edges.empty();
        if (loop) {
            if (chip(st.menu_mouth ? "Remove mouth seam" : "Make mouth seam", false, bh)) {
                const int n = retopo_mouth_seam(st, st.menu_edges, !st.menu_mouth);
                std::snprintf(input.notification, sizeof(input.notification),
                              st.menu_mouth ? "Mouth seam off: %d edges" : "Mouth seam: %d edges, a UV seam too", n);
                input.notification_timer = 2.0f;
                st.menu_edges.clear();
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::IsItemHovered())
                tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                        st.menu_mouth ? "Plain edges again, and no UV seam"
                                      : "Where the lips meet the inside of the mouth: a UV seam, and the top lip never welds to the bottom one", nullptr);
        }
        if (const RetopoStroke* k = st.first_selected()) {
            label_item(UiFont::SansSemibold, 13.0f, k->closed ? donut_col : strip_col, k->name.c_str(), 0.0f, 20.0f);
            retopo_sliders(input, st, sh, sgap, 150.0f, TipSide::Below);
            if (chip("Delete strip", false, bh)) { st.delete_selected(); ImGui::CloseCurrentPopup(); }
        } else if (st.built && st.clip_face < st.result.face_count()) {
            delete_piece_chip();
        } else if (!loop) {
            ImGui::CloseCurrentPopup();   // it went away
        }
        ImGui::EndPopup();
    }
    // Wand (main.cpp opened it on a hole): every way to fill it. Hovering one puts it on
    // the model (the last one hovered stays up), a click keeps it; closing the menu any
    // other way (click away, Esc) leaves the hole as it was.
    if (input.retopo_wand_request) {
        input.retopo_wand_request = false;
        const ImVec2 mp = ImGui::GetIO().MousePos;
        ImGui::SetNextWindowPos(ImVec2(mp.x + 18.0f, mp.y + 12.0f), ImGuiCond_Always);
        ImGui::OpenPopup("##retopoWand");
    }
    if (st.wand_open) {
        if (ImGui::BeginPopup("##retopoWand", ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings)) {
            window_panel(12.0f);
            label_item(UiFont::SansSemibold, 13.0f, kText, "Fill this hole", 0.0f, 20.0f);
            int keep = -2;
            for (int k = 0; k < (int)st.wand_opts.size(); k++) {
                ImGui::PushID(k);
                if (chip(st.wand_opts[k].label, st.wand_shown == k, bh)) keep = k;
                if (ImGui::IsItemHovered()) retopo_wand_show(st, k);
                ImGui::SameLine(0.0f, 8.0f);
                label_item(UiFont::Mono, 12.0f, kMuted, st.wand_opts[k].counts, 0.0f, bh);
                ImGui::PopID();
            }
            label_item(UiFont::Sans, 12.0f, kMuted,
                       st.wand_keep_shown ? "Click away keeps it \xC2\xB7 Esc takes it back"
                                          : "Click one to keep it \xC2\xB7 Esc leaves the hole open", 0.0f, 18.0f);
            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) keep = -1;
            if (keep >= -1) {
                retopo_wand_close(st, keep);
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        } else {
            // Clicked away: a plain wand menu leaves the hole, a spine's keeps its fill.
            retopo_wand_close(st, st.wand_keep_shown ? st.wand_shown : -1);
        }
    }
    // Wand right-click (main.cpp asks): Copy the piece under the pointer, Paste the copy
    // onto the lasso drawn round bare sculpt. Paste stays greyed until both exist.
    if (input.retopo_clip_menu_request) {
        input.retopo_clip_menu_request = false;
        ImGui::SetNextWindowPos(ImGui::GetIO().MousePos, ImGuiCond_Always);
        ImGui::OpenPopup("##retopoClip");
    }
    if (ImGui::BeginPopup("##retopoClip", ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings)) {
        window_panel(12.0f);
        const bool can_copy = st.built && st.clip_face < st.result.face_count();
        const bool can_paste = st.has_clip() && st.paste_ready;
        if (chip("Copy piece", false, bh, can_copy)) {
            input.retopo_copy_request = true;
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsItemHovered())
            tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                    can_copy ? "Copy the piece under the pointer" : "Right-click on some quads to copy them", nullptr);
        if (chip("Paste piece", false, bh, can_paste)) {
            input.retopo_paste_request = true;
            ImGui::CloseCurrentPopup();
        }
        if (ImGui::IsItemHovered())
            tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left,
                    can_paste ? "Drop the copy onto the lasso, fitted to what's there"
                    : st.has_clip() ? "Drag the wand round bare sculpt first: that's where it goes"
                                    : "Copy a piece first", nullptr);
        if (can_copy) delete_piece_chip();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    end_panel();

    // A paste just made: Scale / Twist / Offset float by the pointer and re-make it live
    // (one undo step, whatever they do). Like the stroke panel below: not a popup, so a
    // press elsewhere closes it and still does what it does.
    static ImVec2 paste_at, paste_size(190.0f, 150.0f);
    if (input.retopo_paste_panel) {
        input.retopo_paste_panel = false;
        const ImVec2 mp = ImGui::GetIO().MousePos;
        paste_at = ImVec2(mp.x + 24.0f, mp.y + 16.0f);
    }
    if (st.paste_open && input.interaction_mode == InputState::InteractionMode::RETOPO) {
        ImVec2 p = paste_at;
        if (p.x + paste_size.x > win_w - 8.0f) p.x = paste_at.x - 48.0f - paste_size.x;
        if (p.y + paste_size.y > win_h - 8.0f) p.y = std::max(8.0f, (float)win_h - 8.0f - paste_size.y);
        begin_panel("##retopoPaste", p, ImVec2(0, 0), ImVec2(10.0f, 8.0f), 6.0f, 12.0f);
        char head[96];
        std::snprintf(head, sizeof head, "Pasted %s", st.clip.name.c_str());
        label_item(UiFont::SansSemibold, 13.0f, st.clip.closed ? donut_col : strip_col, head, 0.0f, 20.0f);
        ImGui::BeginGroup();
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, sgap));
        float scale = st.paste_scale, twist = st.paste_twist, offset = st.paste_offset, wh, t;
        char txt[32];
        std::snprintf(txt, sizeof txt, "Scale: %.2fx", scale);
        t = retopo_slider("##pscale", 150.0f, sh, (scale - 0.5f) / 1.5f, txt,
                          "Bigger or smaller than the fit worked out (wheel steps it)", TipSide::Below, &wh, false);
        if (t >= 0.0f) scale = 0.5f + std::round(t * 30.0f) / 20.0f;
        if (wh != 0.0f) scale = std::max(0.5f, std::min(2.0f, scale + (wh > 0.0f ? 0.05f : -0.05f)));
        std::snprintf(txt, sizeof txt, "Twist: %.0f\xC2\xB0", twist);
        t = retopo_slider("##ptwist", 150.0f, sh, (twist + 180.0f) / 360.0f, txt,
                          "Turn it round the surface's axis (wheel steps it)", TipSide::Below, &wh, false);
        if (t >= 0.0f) twist = -180.0f + std::round(t * 72.0f) * 5.0f;
        if (wh != 0.0f) twist = std::max(-180.0f, std::min(180.0f, twist + (wh > 0.0f ? 5.0f : -5.0f)));
        std::snprintf(txt, sizeof txt, "Offset: %+.2f", offset);
        t = retopo_slider("##poffset", 150.0f, sh, (offset + 1.0f) / 2.0f, txt,
                          "Slide it along the axis: up or down a horn (wheel steps it)", TipSide::Below, &wh, false);
        if (t >= 0.0f) offset = -1.0f + std::round(t * 40.0f) / 20.0f;
        if (wh != 0.0f) offset = std::max(-1.0f, std::min(1.0f, offset + (wh > 0.0f ? 0.05f : -0.05f)));
        ImGui::PopStyleVar();
        ImGui::EndGroup();
        if (scale != st.paste_scale || twist != st.paste_twist || offset != st.paste_offset) {
            st.paste_scale = scale; st.paste_twist = twist; st.paste_offset = offset;
            input.retopo_paste_redo = true;
        }
        paste_size = ImGui::GetWindowSize();
        const bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows
                                                 | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        if (!over && !ImGui::IsAnyItemActive() && (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1)))
            retopo_paste_close(st);
        end_panel();
    }

    // Contours just made: their two counts float by the pointer while the wheel can still
    // re-make them, with the wheel each answers to. The - / + chips step them as a notch
    // would (a pen has no wheel). Like the paste panel, not a popup: the next press
    // anywhere else keeps the tube (retopo_frame closes it) and still does what it does.
    static ImVec2 contour_at, contour_size(200.0f, 120.0f);
    if (input.retopo_contour_panel) {
        input.retopo_contour_panel = false;
        const ImVec2 mp = ImGui::GetIO().MousePos;
        contour_at = ImVec2(mp.x + 24.0f, mp.y + 16.0f);
    }
    if (st.grid_open && st.grid_contour && input.interaction_mode == InputState::InteractionMode::RETOPO) {
        ImVec2 p = contour_at;
        if (p.x + contour_size.x > win_w - 8.0f) p.x = contour_at.x - 48.0f - contour_size.x;
        if (p.y + contour_size.y > win_h - 8.0f) p.y = std::max(8.0f, (float)win_h - 8.0f - contour_size.y);
        begin_panel("##retopoContour", p, ImVec2(0, 0), ImVec2(10.0f, 8.0f), 6.0f, 12.0f);
        label_item(UiFont::SansSemibold, 13.0f, strip_col, "Contours", 0.0f, 20.0f);
        {
            char turn[48];
            std::snprintf(turn, sizeof turn, "%s - %s rotate", input.key_label(KeyAction::BRUSH_PREV),
                          input.key_label(KeyAction::BRUSH_NEXT));
            ImGui::SameLine(0.0f, 10.0f);
            label_item(UiFont::Mono, 12.0f, kMuted, turn, 0.0f, 20.0f);
        }
        auto row = [&](const char* id, const char* what, int n, const char* wheel, float& notches) {
            ImGui::PushID(id);
            char num[16];
            std::snprintf(num, sizeof num, "%d", n);
            label_item(UiFont::Sans, 12.0f, kText, what, 48.0f, bh);
            ImGui::SameLine(0.0f, 6.0f);
            if (chip("-", false, bh)) notches -= 1.0f;
            ImGui::SameLine(0.0f, 4.0f);
            label_item(UiFont::Mono, 12.0f, kText, num, 28.0f, bh);
            ImGui::SameLine(0.0f, 4.0f);
            if (chip("+", false, bh)) notches += 1.0f;
            ImGui::SameLine(0.0f, 8.0f);
            label_item(UiFont::Mono, 12.0f, kMuted, wheel, 0.0f, bh);
            ImGui::PopID();
        };
        row("rings", "Rings", st.grid_rings, "wheel", st.grid_wheel);
        row("round", "Round", st.grid_sides, "Ctrl+wheel", st.grid_wheel_ctrl);
        label_item(UiFont::Sans, 12.0f, kText, "Tip", 48.0f, bh);
        ImGui::SameLine(0.0f, 6.0f);
        if (chip("Open", !st.grid_tip, bh) && st.grid_tip) st.grid_tip_set = 0;
        ImGui::SameLine(0.0f, 4.0f);
        if (chip("Closed", st.grid_tip, bh) && !st.grid_tip) st.grid_tip_set = 1;
        if (!st.grid_joints.empty()) {
            char num[16];
            if (st.grid_knee && st.grid_joints_laid) std::snprintf(num, sizeof num, "kneecap");
            else std::snprintf(num, sizeof num, "%d", st.grid_joints_laid);
            label_item(UiFont::Sans, 12.0f, kText, "Joints", 48.0f, bh);
            ImGui::SameLine(0.0f, 6.0f);
            label_item(UiFont::Mono, 12.0f, kText, num, 60.0f, bh);
        }
        label_item(UiFont::Sans, 12.0f, kMuted, "Click on to keep \xC2\xB7 Ctrl+Z takes it back", 0.0f, 18.0f);
        contour_size = ImGui::GetWindowSize();
        end_panel();
    }

    // A stroke just drawn: the same sliders float beside where the pen let go, for it
    // (it's the selection). Not a popup: a popup swallows the next click outside it just
    // to close, and that click is the next stroke. This one only holds the mouse while
    // hovered; a press anywhere else closes it and still draws. Gone too once the
    // strip is let go of (any press on the model).
    static bool quick = false;
    static ImVec2 quick_at, quick_size(190.0f, 150.0f);
    if (input.retopo_menu_auto) {
        input.retopo_menu_auto = false;
        quick = true;
        const ImVec2 mp = ImGui::GetIO().MousePos;
        quick_at = ImVec2(mp.x + 24.0f, mp.y + 16.0f);
    }
    if (quick && ImGui::IsPopupOpen("##retopoMenu")) quick = false;   // right-click wins
    const RetopoStroke* qs = quick ? st.first_selected() : nullptr;
    if (quick && (!qs || qs->frozen || input.interaction_mode != InputState::InteractionMode::RETOPO))
        quick = false;
    if (quick) {
        // On screen: flip to the pointer's other side when it would run off an edge.
        ImVec2 p = quick_at;
        if (p.x + quick_size.x > win_w - 8.0f) p.x = quick_at.x - 48.0f - quick_size.x;
        if (p.y + quick_size.y > win_h - 8.0f) p.y = std::max(8.0f, (float)win_h - 8.0f - quick_size.y);
        begin_panel("##retopoQuick", p, ImVec2(0, 0), ImVec2(10.0f, 8.0f), 6.0f, 12.0f);
        label_item(UiFont::SansSemibold, 13.0f, qs->closed ? donut_col : strip_col, qs->name.c_str(), 0.0f, 20.0f);
        retopo_sliders(input, st, sh, sgap, 150.0f, TipSide::Below);
        quick_size = ImGui::GetWindowSize();
        const bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows
                                                 | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        if (!over && !ImGui::IsAnyItemActive() && (ImGui::IsMouseClicked(0) || ImGui::IsMouseClicked(1)))
            quick = false;
        end_panel();
    }
}

// Colours in UV mode, by mesh: each mesh one hue (its brackets and outline in the 3D view
// wear it plain), its islands lighter and darker steps of it, so which mesh an island
// belongs to reads at a glance in the square. Hues walk the circle by the golden ratio
// from the mesh's id, so a newly added mesh never comes out like its neighbour; the
// offset starts mesh 1 on coral. Islands step along their own golden walk in brightness
// (and a hair of hue), so neighbours in the packing's order never come out alike. DOS
// cycles its own palette, the bright colour and its dark twin.
namespace {
const ImU32 kDosMesh[] = {cga::light_cyan, cga::light_green, cga::yellow, cga::light_magenta, cga::light_red};
const ImU32 kDosDark[] = {IM_COL32(0x00, 0xAA, 0xAA, 255), IM_COL32(0x00, 0xAA, 0x00, 255), IM_COL32(0xAA, 0x55, 0x00, 255),
                          IM_COL32(0xAA, 0x00, 0xAA, 255), IM_COL32(0xAA, 0x00, 0x00, 255)};
float uv_mesh_hue(uint32_t mesh) { return std::fmod(mesh * 0.618034f + 0.402f, 1.0f); }
}  // namespace

ImU32 uv_mesh_color(uint32_t mesh, float a) {
    if (g_dos) return with_alpha(kDosMesh[mesh % 5], a);
    float r, g, b;
    ImGui::ColorConvertHSVtoRGB(uv_mesh_hue(mesh), 0.62f, 0.97f, r, g, b);
    return ImGui::GetColorU32(ImVec4(r, g, b, a));
}

ImU32 uv_island_color(uint32_t mesh, uint32_t c, float a) {
    if (g_dos) return with_alpha((c & 1 ? kDosDark : kDosMesh)[mesh % 5], a);
    const float f = std::fmod(c * 0.618034f, 1.0f);   // 0 = the first island: lightest
    float r, g, b;
    ImGui::ColorConvertHSVtoRGB(std::fmod(uv_mesh_hue(mesh) + (f - 0.5f) * 0.06f + 1.0f, 1.0f),
                                0.42f + 0.4f * f, 1.0f - 0.42f * f, r, g, b);
    return ImGui::GetColorU32(ImVec4(r, g, b, a));
}

ImU32 uv_island_shade(uint32_t mesh, uint32_t c, float a, bool pinned, bool picked) {
    if (g_dos) return picked ? with_alpha(cga::white, a) : pinned ? with_alpha(cga::light_gray, a) : uv_island_color(mesh, c, a);
    // Pinned: a steel grey. Every hue can be some mesh's, but none of them is this pale.
    const ImU32 base = pinned ? with_alpha(IM_COL32(150, 163, 182, 255), a) : uv_island_color(mesh, c, a);
    if (!picked) return base;
    auto up = [](ImU32 v) { return v + (255 - v) * 6 / 10; };
    return IM_COL32(up(base & 255), up(base >> 8 & 255), up(base >> 16 & 255), base >> 24);
}

namespace {

// A retopo mesh as its layout covers it, the inside of the mouth included (uv_mesh). Kept: the panel
// goes over it several times a frame.
const RetopoMesh& uv_whole(const RetopoState& st) {
    if (!st.uv.mouth_faces) return st.result;
    struct Kept { const RetopoState* st = nullptr; uint64_t rev = 0; uint32_t faces = 0, mouth = 0; RetopoMesh rm; };
    static Kept kept[16];
    static int next = 0;
    for (Kept& k : kept)
        if (k.st == &st && k.rev == st.rev && k.faces == st.result.face_count() && k.mouth == st.uv.mouth_faces) return k.rm;
    Kept& k = kept[next];
    next = (next + 1) % 16;
    k.st = &st; k.rev = st.rev; k.faces = st.result.face_count(); k.mouth = st.uv.mouth_faces;
    k.rm = uv_mesh(st.result, st.uv);
    return k.rm;
}

// Each island's outline as closed loops of corners (an edge two of its faces share,
// with the same UVs both sides, is inside it). Corner numbers stay good while islands
// are moved, turned or scaled, so this is only redone when the islands themselves
// change. `loops` holds each loop's corners, then ~0u.
struct UvOutline { const UvLayout* L = nullptr; uint64_t key = 0; std::vector<uint32_t> loops; };

const std::vector<uint32_t>& uv_outline(const RetopoMesh& rm, const UvLayout& L) {
    static UvOutline cache[8];
    static int next = 0;
    uint64_t key = L.key * 1099511628211ull + L.charts;
    for (uint32_t c : L.face_chart) key = key * 31 + c;
    key = key * 31 + rm.faces.size();
    for (UvOutline& o : cache) if (o.L == &L && o.key == key) return o.loops;
    UvOutline& o = cache[next];
    next = (next + 1) % 8;
    o.L = &L; o.key = key; o.loops.clear();
    // Every edge of every island face, by its two vertices (low first) and island.
    struct Ed { uint32_t isl, lo, hi, j0, j1; };
    static std::vector<Ed> ed;
    ed.clear();
    for (uint32_t f = 0; f < rm.face_count(); f++) {
        const uint32_t isl = L.face_chart[f];
        if (isl >= L.charts) continue;
        const uint32_t a0 = rm.face_off[f], a1 = rm.face_off[f + 1];
        for (uint32_t j = a0; j < a1; j++) {
            const uint32_t jn = j + 1 < a1 ? j + 1 : a0;
            const uint32_t a = rm.faces[j], b = rm.faces[jn];
            ed.push_back({isl, std::min(a, b), std::max(a, b), j, jn});
        }
    }
    std::sort(ed.begin(), ed.end(), [](const Ed& x, const Ed& y) {
        return x.isl != y.isl ? x.isl < y.isl : x.lo != y.lo ? x.lo < y.lo : x.hi < y.hi; });
    auto same_uv = [&](uint32_t p, uint32_t q) { return L.uv[2 * p] == L.uv[2 * q] && L.uv[2 * p + 1] == L.uv[2 * q + 1]; };
    // The outline's edges, each one way round (as its face winds), keyed by where it starts.
    static std::vector<Ed> out;
    out.clear();
    for (size_t i = 0; i < ed.size();) {
        size_t e = i + 1;
        while (e < ed.size() && ed[e].isl == ed[i].isl && ed[e].lo == ed[i].lo && ed[e].hi == ed[i].hi) e++;
        const bool inside = e - i == 2 && same_uv(ed[i].j0, ed[i + 1].j1) && same_uv(ed[i].j1, ed[i + 1].j0);
        if (!inside) for (size_t q = i; q < e; q++) out.push_back({ed[q].isl, rm.faces[ed[q].j0], 0, ed[q].j0, ed[q].j1});
        i = e;
    }
    std::sort(out.begin(), out.end(), [](const Ed& x, const Ed& y) { return x.isl != y.isl ? x.isl < y.isl : x.lo < y.lo; });
    // Walk them into loops: from an edge's end, the unused edge of the same island that
    // starts at that vertex with the same UV.
    static std::vector<uint8_t> used;
    used.assign(out.size(), 0);
    for (size_t s = 0; s < out.size(); s++) {
        if (used[s]) continue;
        size_t cur = s;
        while (!used[cur]) {
            used[cur] = 1;
            o.loops.push_back(out[cur].j0);
            const uint32_t isl = out[cur].isl, v = rm.faces[out[cur].j1], jend = out[cur].j1;
            size_t lo = 0, hi = out.size();
            while (lo < hi) {   // first edge of (isl, v)
                const size_t mid = (lo + hi) / 2;
                if (out[mid].isl < isl || (out[mid].isl == isl && out[mid].lo < v)) lo = mid + 1; else hi = mid;
            }
            size_t nx = SIZE_MAX;
            for (size_t q = lo; q < out.size() && out[q].isl == isl && out[q].lo == v; q++)
                if (!used[q] && same_uv(out[q].j0, jend)) { nx = q; break; }
            if (nx == SIZE_MAX) break;
            cur = nx;
        }
        o.loops.push_back(~0u);
    }
    return o.loops;
}

// A pushpin, its point at the bottom, s high, middle at c. Dark behind, so it shows on any island.
void draw_pin(ImDrawList* dl, ImVec2 c, float s, ImU32 col, bool halo) {
    const ImVec2 head(c.x, c.y - s * 0.2f), tip(c.x, c.y + s * 0.5f);
    if (halo) {
        const ImU32 dark = IM_COL32(0, 0, 0, 190);
        dl->AddLine(head, ImVec2(tip.x, tip.y + 1.5f), dark, s * 0.13f + 3.0f);
        dl->AddCircleFilled(head, s * 0.3f + 1.5f, dark);
    }
    dl->AddLine(head, tip, col, std::max(1.2f, s * 0.13f));
    dl->AddCircleFilled(head, s * 0.3f, col);
}

// The layout drawn into a square on screen (top-left o, size side), magnified `zoom`
// times round UV point c; k dims it (a stale layout). Islands lit_a / lit_b (and any
// marked in lit_mask, one byte per island) stand out and the rest fade; lit_a and the mask are the
// picked ones, lighter. With pick,
// returns the island under `mouse` (~0u for none). pad_uv: the padding, in UV units,
// drawn as a band that wide on each island's outline (half outside, so two islands
// whose bands just touch sit exactly the padding apart).
uint32_t draw_uv_islands(ImDrawList* dl, uint32_t mesh, const RetopoMesh& rm, const UvLayout& L, ImVec2 o, float side,
                         float zoom, ImVec2 c, float k, uint32_t lit_a, uint32_t lit_b, bool pick, ImVec2 mouse,
                         const std::vector<uint8_t>* lit_mask = nullptr, float pad_uv = 0.0f) {
    const float s = side * zoom, mx = o.x + side * 0.5f, my = o.y + side * 0.5f;
    auto at = [&](uint32_t corner) {   // v up in UV, y down on screen
        return ImVec2(mx + (L.uv[2 * corner] - c.x) * s, my - (L.uv[2 * corner + 1] - c.y) * s);
    };
    const bool any_lit = lit_a < L.charts || lit_b < L.charts || lit_mask;
    auto isl_picked = [&](uint32_t i) { return i == lit_a || (lit_mask && i < lit_mask->size() && (*lit_mask)[i]); };
    uint32_t under = ~0u;
    if (pad_uv > 0.0f && !L.face_chart.empty()) {
        // The padding band under the faces: true to size, but never thinner than a hair.
        const float bw = std::max(1.5f, pad_uv * s);
        const std::vector<uint32_t>& loops = uv_outline(rm, L);
        static std::vector<ImVec2> ring;
        ring.clear();
        uint32_t isl = ~0u;
        for (uint32_t j : loops) {
            if (j != ~0u) {
                if (ring.empty()) {   // the island of the loop's first corner's face
                    const uint32_t f = (uint32_t)(std::upper_bound(rm.face_off.begin(), rm.face_off.end(), j) - rm.face_off.begin()) - 1;
                    isl = L.face_chart[f];
                }
                ring.push_back(at(j));
                continue;
            }
            if (ring.size() >= 3) {
                const bool lit = isl == lit_a || isl == lit_b || (lit_mask && isl < lit_mask->size() && (*lit_mask)[isl]);
                dl->AddPolyline(ring.data(), (int)ring.size(), uv_island_shade(mesh, isl, (any_lit && !lit ? 0.22f : 0.45f) * k, L.pinned(isl), isl_picked(isl)),
                                ImDrawFlags_Closed, bw);
            }
            ring.clear();
        }
    }
    ImVec2 pts[64];
    for (uint32_t f = 0; f < rm.face_count(); f++) {
        const uint32_t isl = L.face_chart[f];
        if (isl == ~0u) continue;
        const uint32_t base = rm.face_off[f], n = std::min<uint32_t>(rm.face_size(f), 64);
        for (uint32_t j = 0; j < n; j++) pts[j] = at(base + j);
        const bool lit = isl == lit_a || isl == lit_b || (lit_mask && isl < lit_mask->size() && (*lit_mask)[isl]);
        const bool pin = L.pinned(isl), sel = isl_picked(isl);
        dl->AddConvexPolyFilled(pts, (int)n, uv_island_shade(mesh, isl, (any_lit ? (lit ? 0.6f : 0.18f) : 0.30f) * k, pin, sel));
        dl->AddPolyline(pts, (int)n, uv_island_shade(mesh, isl, (any_lit && !lit ? 0.5f : 0.95f) * k, pin, sel),
                        ImDrawFlags_Closed, lit ? 1.5f : 1.0f);
        if (pick && under == ~0u) {
            bool in = false;
            for (uint32_t i = 0, j = n - 1; i < n; j = i++)
                if ((pts[i].y > mouse.y) != (pts[j].y > mouse.y)
                    && mouse.x < pts[j].x + (pts[i].x - pts[j].x) * (mouse.y - pts[j].y) / (pts[i].y - pts[j].y))
                    in = !in;
            if (in) under = isl;
        }
    }
    // A pin on each pinned island: on the face nearest its middle, so a horseshoe's isn't in the gap.
    for (uint32_t i = 0; i < L.charts; i++) {
        if (!L.pinned(i)) continue;
        auto middle = [&](uint32_t f) {
            ImVec2 m(0, 0);
            const uint32_t n = rm.face_size(f);
            for (uint32_t j = rm.face_off[f]; j < rm.face_off[f + 1]; j++) { const ImVec2 q = at(j); m.x += q.x / n; m.y += q.y / n; }
            return m;
        };
        ImVec2 mid(0, 0), best(0, 0);
        uint32_t nf = 0;
        for (uint32_t f = 0; f < rm.face_count(); f++)
            if (L.face_chart[f] == i) { const ImVec2 q = middle(f); mid.x += q.x; mid.y += q.y; nf++; }
        if (!nf) continue;
        mid.x /= nf; mid.y /= nf;
        float near2 = FLT_MAX;
        for (uint32_t f = 0; f < rm.face_count(); f++) {
            if (L.face_chart[f] != i) continue;
            const ImVec2 q = middle(f);
            const float d2 = (q.x - mid.x) * (q.x - mid.x) + (q.y - mid.y) * (q.y - mid.y);
            if (d2 < near2) { near2 = d2; best = q; }
        }
        draw_pin(dl, best, side > 420.0f ? 18.0f : 13.0f, IM_COL32(255, 255, 255, (int)(255 * std::min(1.0f, k + 0.2f))), true);
    }
    return under;
}

}  // namespace

namespace {

// The mouth card's Paint half: bumps and colour, straight onto the sheet (MouthPaint). The canvas is the
// picture as floats while it's worked on; a stroke goes into the mouth when it's let go, one undo step.
struct MouthPainting {
    bool on = false, mirror = true, loaded = false;
    MouthCanvas::Tool tool = MouthCanvas::Raise;
    float size = 0.12f, strength = 0.5f;           // size: the radius, of half the mouth's width
    MouthCanvas canvas;
    ImTextureData* tex = nullptr;
    bool stroke = false, bumps = false;            // bumps: what this stroke is changing, else colour
    float u = 0.0f, v = 0.0f;                      // where its last dab went
    uint64_t rev = 0;
} g_mouth_paint;

void mouth_paint_show(MouthPainting& p, const MouthCanvas::Box& b) {
    if (b.empty()) return;
    if (!p.tex) {
        p.tex = IM_NEW(ImTextureData)();
        p.tex->Create(ImTextureFormat_RGBA32, MouthPaint::N, MouthPaint::N);
        ImGui::RegisterUserTexture(p.tex);
    }
    p.canvas.shade(b, (uint8_t*)p.tex->GetPixels());
    if (p.tex->Status != ImTextureStatus_OK && p.tex->Status != ImTextureStatus_WantUpdates) return;   // it goes up whole
    ImTextureRect r = {(unsigned short)b.x0, (unsigned short)b.y0, (unsigned short)(b.x1 - b.x0), (unsigned short)(b.y1 - b.y0)};
    ImTextureRect& a = p.tex->UpdateRect;
    if (p.tex->Status == ImTextureStatus_OK) { p.tex->Updates.resize(0); a = r; }   // ImGui resets this list for its font atlas only
    else {
        const int x1 = std::max(a.x + a.w, r.x + r.w), y1 = std::max(a.y + a.h, r.y + r.h);
        a.x = std::min(a.x, r.x); a.y = std::min(a.y, r.y);
        a.w = (unsigned short)(x1 - a.x); a.h = (unsigned short)(y1 - a.y);
    }
    p.tex->Updates.push_back(r);
    p.tex->SetStatus(ImTextureStatus_WantUpdates);
}

const MouthCanvas::Box kMouthAll = {0, 0, MouthPaint::N, MouthPaint::N};

// The tools' two rows. True = the paint changed (Fill, Clear, Ready-made): canvas.from has it.
bool mouth_paint_tools(InputState& input, MouthPainting& p, const MouthSheet& sheet) {
    auto tip = [](const char* t) { if (ImGui::IsItemHovered()) tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below, t, nullptr); };
    auto tool = [&](const char* name, MouthCanvas::Tool t, const char* what) {
        if (chip(name, p.tool == t)) p.tool = t;
        tip(what);
        ImGui::SameLine();
    };
    tool("Raise", MouthCanvas::Raise, "Bumps up, for the bake's normal map: the mesh stays as it is. Ctrl goes down, Shift smooths");
    tool("Lower", MouthCanvas::Lower, "Grooves, for the bake's normal map. Ctrl goes up, Shift smooths");
    tool("Smooth", MouthCanvas::Smooth, "Ease the bumps");
    tool("Colour", MouthCanvas::Color, "Paint the colour beside it. Shift blends what's there");
    ImGui::ColorEdit3("##mouthColour", input.paint_color, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
    tip("The paint colour");
    // Starting points: throat, flesh, gums, tongue, teeth.
    static const uint8_t ready[5][3] = {{52, 18, 24}, {120, 52, 58}, {176, 88, 90}, {196, 102, 104}, {226, 214, 188}};
    for (int i = 0; i < 5; i++) {
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::PushID(i);
        const ImVec4 c(ready[i][0] / 255.0f, ready[i][1] / 255.0f, ready[i][2] / 255.0f, 1.0f);
        if (ImGui::ColorButton("##ready", c, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoDragDrop, ImVec2(18.0f, 18.0f))) {
            input.paint_color[0] = c.x; input.paint_color[1] = c.y; input.paint_color[2] = c.z;
            p.tool = MouthCanvas::Color;
        }
        static const char* const names[5] = {"Throat", "Flesh", "Gums", "Tongue", "Teeth"};
        tip(names[i]);
        ImGui::PopID();
    }
    const float sw = std::max(80.0f, std::min(150.0f, (ImGui::GetContentRegionAvail().x - 300.0f) * 0.5f));
    char txt[24];
    float wheel;
    std::snprintf(txt, sizeof txt, "Size: %d%%", (int)std::lround(p.size * 100.0f));
    float t = retopo_slider("##mouthSize", sw, 30.0f, std::sqrt((p.size - 0.01f) / 0.59f), txt, "The brush, of the mouth's width (the wheel over the mouth changes it too)", TipSide::Below, &wheel, false);
    if (t >= 0.0f) p.size = 0.01f + 0.59f * t * t;
    if (wheel != 0.0f) p.size = std::max(0.01f, std::min(0.6f, p.size * (wheel > 0.0f ? 1.1f : 1.0f / 1.1f)));
    ImGui::SameLine();
    std::snprintf(txt, sizeof txt, "Strength: %d%%", (int)std::lround(p.strength * 100.0f));
    t = retopo_slider("##mouthStrength", sw, 30.0f, p.strength, txt, "How much each stroke does (the pen's pressure too)", TipSide::Below, &wheel, false);
    if (t >= 0.0f) p.strength = std::max(0.05f, std::round(t * 20.0f) / 20.0f);
    if (wheel != 0.0f) p.strength = std::max(0.05f, std::min(1.0f, p.strength + (wheel > 0.0f ? 0.05f : -0.05f)));
    ImGui::SameLine();
    if (chip("Mirror", p.mirror)) p.mirror = !p.mirror;
    tip("Both sides at once");
    ImGui::SameLine();
    bool changed = false;
    if (chip("Fill", false) && !p.stroke) {
        for (size_t i = 0; i < p.canvas.c.size(); i++) p.canvas.c[i] = input.paint_color[i % 3] * 255.0f;
        p.canvas.store(false, true);
        changed = true;
    }
    tip("The whole mouth in the paint colour. The bumps stay");
    ImGui::SameLine();
    if (chip("Clear", false, 30.0f, !p.canvas.from.empty()) && !p.stroke) { p.canvas.load(MouthPaint{}); changed = true; }
    tip("Take all the paint and bumps off");
    ImGui::SameLine();
    if (chip("Ready-made", false) && !p.stroke) { p.canvas.load(retopo_mouth_ready(sheet)); changed = true; }
    tip("A throat, a roof and a tongue to start from, in place of what's painted");
    if (changed) mouth_paint_show(p, kMouthAll);
    return changed;
}

}  // namespace

// The inside of the mouth as a flat sheet (retopo_mouth_sheet), the top lip over the mouth's middle,
// the bottom lip under it, x = 0 running from one to the other. A click makes a point the side, and
// so does the Wand on the model; Mouth middle joins it to its twin, and every other lip point to
// its own. The points inside drag, their twins along; the lips' own only move on the model. +X is
// on the right, as from the front.
void draw_mouth_view(InputState& input, RetopoState& st, int win_w, int win_h) {
    st.mouth_lit = ~0u;
    const bool esc = input.mouth_view_esc;
    input.mouth_view_esc = false;
    if (st.mouth_open == ~0u) {
        if (g_mouth_paint.stroke) g_mouth_paint.stroke = g_mouth_paint.loaded = false;   // closed under the pen: that stroke is off
        return;
    }
    static MouthLips lips;
    if (esc || input.uv_mode || !st.built || retopo_mouth_lips(st.result, st.mouth_open, st.mouth_side, lips)) {
        st.mouth_open = ~0u;   // closed, or an undo took the seam away
        return;
    }
    input.mouth_view_frame = ImGui::GetFrameCount();
    const RetopoMesh& rm = st.result;
    const float top = std::max(g_cmd_bottom, g_modes_bottom) + 12.0f;
    const float bottom = (g_status_top > top ? g_status_top : (float)win_h - kEdge) - 12.0f;
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::SetNextWindowPos(ImVec2(std::max(kEdge + kRailW, g_rail_right) + kEdge, top), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(std::min(560.0f, 0.4f * (float)win_w), std::max(320.0f, std::min(680.0f, bottom - top))),
                             ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(310.0f, 280.0f), ImVec2((float)win_w, (float)win_h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 6.0f));
    ImGui::PushStyleColor(ImGuiCol_ResizeGrip, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ResizeGripHovered, with_alpha(kAccent, 0.6f));
    ImGui::PushStyleColor(ImGuiCol_ResizeGripActive, kAccent);
    const bool shown = ImGui::Begin("##MouthView", nullptr, flags);
    ImGui::PopStyleColor(3);
    if (!shown) { end_panel(); return; }
    window_panel(14.0f);
    {   // A shrinking app window must not strand it off screen.
        const ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
        const ImVec2 c(std::max(0.0f, std::min(p.x, (float)win_w - sz.x)), std::max(0.0f, std::min(p.y, (float)win_h - sz.y)));
        if (c.x != p.x || c.y != p.y) ImGui::SetWindowPos(c);
    }
    const float w = ImGui::GetContentRegionAvail().x, x0 = ImGui::GetCursorPosX();
    auto say = [&](const char* why) {
        std::snprintf(input.notification, sizeof(input.notification), "%s", why);
        input.notification_timer = 3.0f;
    };
    label_item(UiFont::SansSemibold, 14.0f, kText, "Mouth", 0.0f, 30.0f);
    ImGui::SameLine();
    ImGui::SetCursorPosX(x0 + w - text_size(UiFont::Sans, 13.0f, "Close").x - 24.0f);
    if (chip("Close", false)) st.mouth_open = ~0u;
    if (ImGui::IsItemHovered()) tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below, "Esc does too, or Q with the Wand out", nullptr);
    {   // Shape or Paint, on the title's row
        MouthPainting& p = g_mouth_paint;
        const bool can = retopo_mouth_work(rm, lips.top[lips.top_mid]).middle != ~0u;
        if (!can) p.on = false;
        ImGui::SameLine();
        ImGui::SetCursorPosX(x0 + 60.0f);
        if (chip("Shape", !p.on)) p.on = false;
        ImGui::SameLine();
        if (chip("Paint", p.on, 30.0f, can)) p.on = true;
        if (ImGui::IsItemHovered()) tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below,
                                            can ? "Paint bumps and colour inside the mouth, for the bake" : "Make the mouth middle first", nullptr);
    }
    if (st.mouth_auto_side && !lips.picked) { st.mouth_side = lips.top.front(); lips.picked = true; }
    // The work on this mouth, as a copy: a change is one undo step, then goes back in.
    MouthWork work = retopo_mouth_work(rm, lips.top[lips.top_mid]);
    auto store = [&](int tag) {
        st.checkpoint(tag);
        st.result.mouth_work = work;
    };
    // Nobody painted on the ready-made one: moving the middle draws it again, taking it off takes it along.
    auto ready_still = [&]() {
        if (work.middle == ~0u || work.paint.empty()) return false;
        MouthLips on;
        MouthSheet s;
        return !retopo_mouth_lips(rm, work.at, work.middle, on) && on.picked && !retopo_mouth_sheet(rm, on, work, s)
            && retopo_mouth_ready(s).key == work.paint.key;
    };
    // Laid out from the side the middle was made at; one picked since only shows.
    static MouthSheet sheet, trial;
    static MouthLips made;
    MouthPainting& paint = g_mouth_paint;
    if (paint.on) {
        // Someone else changed it (undo, another mesh, a load): the canvas follows.
        const bool other = !paint.loaded || !(paint.canvas.from.bump == work.paint.bump) || !(paint.canvas.from.color == work.paint.color);
        if (other || (paint.stroke && st.rev != paint.rev)) {
            paint.canvas.load(work.paint);
            paint.loaded = true;
            paint.stroke = false;
            mouth_paint_show(paint, kMouthAll);
        }
        if (mouth_paint_tools(input, paint, retopo_mouth_pocket(rm).sheet)) { work.paint = paint.canvas.from; store(0); }
    } else {
    if (chip("Mouth middle", false)) {
        MouthWork w = work;
        w.middle = st.mouth_side;
        const char* why = lips.picked ? retopo_mouth_sheet(rm, lips, w, trial) : "Pick the side point first, here or on the model";
        if (why) say(why);
        else if (w.middle != work.middle) {
            // It comes with a throat, a roof and a tongue. One that's been painted on stays as it is.
            if (w.paint.empty() || ready_still()) w.paint = retopo_mouth_ready(trial);
            work = w;
            store(0);
        }
    }
    if (ImGui::IsItemHovered()) tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below, "Join the side point to its twin, and the rest follow", nullptr);
    if (work.middle != ~0u) {
        ImGui::SameLine();
        if (chip("Clear", false)) {
            if (ready_still()) work.paint = {};
            work.middle = ~0u;
            store(0);
        }
        if (ImGui::IsItemHovered()) tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below, "Take the mouth middle and its rows off", nullptr);
        ImGui::SameLine();
        char txt[24];
        std::snprintf(txt, sizeof txt, "Columns: %d", work.columns);
        float wheel;
        const float t = retopo_slider("##mouthColumns", std::max(90.0f, std::min(180.0f, ImGui::GetContentRegionAvail().x)), 30.0f, (float)(work.columns - 1) / 7.0f, txt,
                                      "Quads across each row, either side of x = 0 (wheel steps it)", TipSide::Below, &wheel, false);
        int n = t >= 0.0f ? 1 + (int)std::lround(t * 7.0f) : work.columns;
        if (wheel != 0.0f) n = std::max(1, std::min(8, n + (wheel > 0.0f ? 1 : -1)));
        if (n != work.columns) { retopo_mouth_set_columns(work, n); store(2); }   // a whole drag is one undo step
        ImGui::SameLine();
        std::snprintf(txt, sizeof txt, "Depth: %d%%", (int)std::lround(work.depth * 100.0f));
        const float t2 = retopo_slider("##mouthDepth", std::max(90.0f, std::min(180.0f, ImGui::GetContentRegionAvail().x)), 30.0f, work.depth / 2.0f, txt,
                                       "How far the mouth opens up behind the lips on the model (wheel steps it)", TipSide::Below, &wheel, false);
        float dp = t2 >= 0.0f ? std::round(t2 * 40.0f) / 20.0f : work.depth;
        if (wheel != 0.0f) dp = std::max(0.0f, std::min(2.0f, dp + (wheel > 0.0f ? 0.05f : -0.05f)));
        if (dp != work.depth) { work.depth = dp; store(3); }
    }
    if (chip("Add edge loop", false)) {
        MouthWork w = work;
        const char* why = retopo_mouth_add_loop(w) ? retopo_mouth_sheet(rm, lips, w, trial) : "No room for another loop";
        if (why) say(why);
        else { work = std::move(w); store(0); }
    }
    if (ImGui::IsItemHovered()) tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Below, "The first makes the gums, each next one goes halfway to the centre. Drag a loop to slide it in or out", nullptr);
    if (!work.loops.empty()) {
        ImGui::SameLine();
        if (chip("Remove loop", false)) { retopo_mouth_remove_loop(work); store(0); }
    }
    }
    // Solved again only when something in it changed. A middle whose side point is gone shows as none.
    auto solve = [&]() {
        static std::vector<float> key, now;
        MouthWork w = work;
        if (w.middle != ~0u && (retopo_mouth_lips(rm, w.at, w.middle, made) || !made.picked)) w.middle = ~0u;
        const MouthLips& on = w.middle != ~0u ? made : lips;
        now.assign({(float)w.middle, (float)w.loops.size(), (float)w.columns});
        now.insert(now.end(), w.loops.begin(), w.loops.end());
        for (const std::vector<uint32_t>* L : {&on.top, &on.bottom})
            for (uint32_t v : *L) for (float f : {(float)v, rm.v[v].x, rm.v[v].y, rm.v[v].z}) now.push_back(f);
        for (const MouthWork::Move& m : w.moves) for (float f : {(float)m.v, (float)m.row, m.du, m.dv}) now.push_back(f);
        if (now != key) {
            retopo_mouth_sheet(rm, on, w, sheet);   // if it can't, the lips alone
            key = now;
        }
        return w.middle != ~0u;
    };
    bool middle = solve();

    const float foot = 22.0f;
    const ImVec2 c0 = ImGui::GetCursorScreenPos();
    const ImVec2 cs(w, std::max(80.0f, ImGui::GetContentRegionAvail().y - foot));
    const ImVec2 c1(c0.x + cs.x, c0.y + cs.y);
    ImGui::InvisibleButton("##mouthSheet", cs);   // a drag on the sheet doesn't move the panel
    const bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(c0, c1, IM_COL32(0, 0, 0, 90), rad(8.0f));

    // The same scale both ways, or the lips' shape is lost; and from the lips alone, so a dragged
    // point doesn't move the view under the pointer.
    const uint32_t n_lip = (uint32_t)(lips.top.size() + lips.bottom.size());
    float half = 1.0f, lo = 0.0f, hi = 0.0f;
    for (size_t i = 0; i < n_lip * 2; i += 2) {
        half = std::max(half, std::fabs(sheet.uv[i]));
        lo = std::min(lo, sheet.uv[i + 1]);
        hi = std::max(hi, sheet.uv[i + 1]);
    }
    const float k = std::min((cs.x * 0.5f - 24.0f) / half, (cs.y - 68.0f) / std::max(1e-6f, hi - lo));
    const ImVec2 mid(std::floor((c0.x + c1.x) * 0.5f), std::floor((c0.y + c1.y) * 0.5f + 0.5f * (hi + lo) * k));
    // A drag: the point keeps to the pointer where it was taken hold of, inside the panel and on
    // its own side of x = 0.
    const ImVec2 mp = ImGui::GetIO().MousePos;
    static struct { bool on = false, moved = false, loop = false; MouthSheet::Name p; ImVec2 from, off; uint64_t rev = 0; } drag;
    auto same = [](const MouthSheet::Name& a, const MouthSheet::Name& b) { return a.v == b.v && a.row == b.row; };
    if (!held || (drag.moved && st.rev != drag.rev)) drag.on = false;   // let go, or an undo came in between
    if (paint.on) drag.on = false;
    const bool pulled = drag.on && (drag.moved || std::hypot(mp.x - drag.from.x, mp.y - drag.from.y) > 3.0f);
    if (pulled && drag.loop) {   // a whole loop, by the point it was taken hold of nearest
        MouthWork w = work;
        retopo_mouth_slide(w, sheet, drag.p, (mp.x + drag.off.x - mid.x) / k, (mid.y - mp.y - drag.off.y) / k);
        if (w.loops != work.loops) {
            if (!drag.moved) st.checkpoint();
            drag.moved = true;
            drag.rev = st.rev;
            work = std::move(w);
            st.result.mouth_work = work;
            middle = solve();
        }
    } else if (pulled)
        for (uint32_t i = n_lip; i < sheet.id.size(); i++) {
            if (!same(sheet.name[i], drag.p) || sheet.name[i].side != drag.p.side) continue;
            float u = (std::max(c0.x + 6.0f, std::min(c1.x - 6.0f, mp.x + drag.off.x)) - mid.x) / k;
            const float v = (mid.y - std::max(c0.y + 6.0f, std::min(c1.y - 6.0f, mp.y + drag.off.y))) / k;
            if (drag.p.side) u = (float)drag.p.side * std::max(0.004f, u * (float)drag.p.side);
            const float du = u - sheet.uv[i * 2], dv = v - sheet.uv[i * 2 + 1];
            if (du == 0.0f && dv == 0.0f) break;
            if (!drag.moved) st.checkpoint();   // the whole drag is one undo step
            drag.moved = true;
            drag.rev = st.rev;
            retopo_mouth_move(work, drag.p, du, dv);
            st.result.mouth_work = work;
            middle = solve();
            break;
        }
    const MouthLips& laid = middle ? made : lips;
    auto at = [&](uint32_t p) { return ImVec2(mid.x + sheet.uv[p * 2] * k, mid.y - sheet.uv[p * 2 + 1] * k); };
    const ImU32 violet = IM_COL32(190, 105, 255, 255), side_col = IM_COL32(255, 160, 40, 255);
    const uint32_t nt = (uint32_t)laid.top.size(), nb = (uint32_t)laid.bottom.size();
    // The outline: over the top lip to +X, down that side, back under the bottom lip, up the other.
    static std::vector<ImVec2> rim;
    rim.clear();
    for (uint32_t i = 0; i < nt; i++) rim.push_back(at(i));
    for (uint32_t i = nb; i-- > 0;) if (i > 0 && i + 1 < nb) rim.push_back(at(nt + i));
    if (paint.on) {
        const float R = MouthPaint::R;
        const float pu = (mp.x - mid.x) / k, pv = (mid.y - mp.y) / k;
        if (hov && !held && ImGui::GetIO().MouseWheel != 0.0f)
            paint.size = std::max(0.01f, std::min(0.6f, paint.size * std::pow(1.1f, ImGui::GetIO().MouseWheel)));
        // Dabs an eighth of the brush apart, from the last one to the pointer.
        if (ImGui::IsItemActivated()) {
            paint.stroke = true;
            paint.rev = st.rev;
            paint.bumps = paint.tool != MouthCanvas::Color;
            paint.u = pu; paint.v = pv;
        }
        if (paint.stroke && held) {
            const bool shift = ImGui::GetIO().KeyShift, ctrl = ImGui::GetIO().KeyCtrl;
            MouthCanvas::Tool t = paint.bumps ? paint.tool : shift ? MouthCanvas::SmoothColor : MouthCanvas::Color;
            if (paint.bumps && t == MouthCanvas::Color) t = MouthCanvas::Raise;   // a tool picked mid-stroke waits for the next
            if (paint.bumps && shift) t = MouthCanvas::Smooth;
            else if (ctrl && t == MouthCanvas::Raise) t = MouthCanvas::Lower;
            else if (ctrl && t == MouthCanvas::Lower) t = MouthCanvas::Raise;
            const float base = t == MouthCanvas::Raise || t == MouthCanvas::Lower ? 0.06f : t == MouthCanvas::Color ? 0.35f : 0.6f;
            const float amount = base * paint.strength * input.mouth_pressure;
            const float rgb[3] = {input.paint_color[0] * 255.0f, input.paint_color[1] * 255.0f, input.paint_color[2] * 255.0f};
            const float gap = std::max(0.003f, paint.size * 0.125f), len = std::hypot(pu - paint.u, pv - paint.v);
            MouthCanvas::Box box;
            if (ImGui::IsItemActivated()) box.add(paint.canvas.dab(t, pu, pv, paint.size, amount, rgb, paint.mirror));
            const float du = len > 0.0f ? (pu - paint.u) / len * gap : 0.0f, dv = len > 0.0f ? (pv - paint.v) / len * gap : 0.0f;
            for (int n = std::min(2000, (int)(len / gap)); n > 0; n--) {
                paint.u += du;
                paint.v += dv;
                box.add(paint.canvas.dab(t, paint.u, paint.v, paint.size, amount, rgb, paint.mirror));
            }
            mouth_paint_show(paint, box);
            input.wake_requested = true;
        } else if (paint.stroke) {   // let go
            paint.stroke = false;
            work.paint = paint.canvas.store(paint.bumps, !paint.bumps);
            store(0);
        }
        auto tuv = [&](uint32_t i) { return ImVec2((sheet.uv[i * 2] + R) / (2.0f * R), (R - sheet.uv[i * 2 + 1]) / (2.0f * R)); };
        dl->PushClipRect(c0, c1, true);
        if (paint.tex)
            for (size_t q = 0; q < sheet.quads.size(); q += 4) {
                const uint32_t* c = &sheet.quads[q];
                dl->AddImageQuad(paint.tex->GetTexRef(), at(c[0]), at(c[1]), at(c[2]), at(c[3]), tuv(c[0]), tuv(c[1]), tuv(c[2]), tuv(c[3]));
            }
        for (size_t i = 1; i < sheet.middle.size(); i++) dl->AddLine(at(sheet.middle[i - 1]), at(sheet.middle[i]), with_alpha(side_col, 0.45f), 1.5f);
        dl->AddPolyline(rim.data(), (int)rim.size(), violet, ImDrawFlags_Closed, 2.0f);
        if (hov || held) {
            dl->AddCircle(mp, paint.size * k, IM_COL32(0, 0, 0, 160), 0, 3.0f);
            dl->AddCircle(mp, paint.size * k, IM_COL32(255, 255, 255, 230), 0, 1.5f);
            if (paint.mirror) dl->AddCircle(ImVec2(2.0f * mid.x - mp.x, mp.y), paint.size * k, IM_COL32(255, 255, 255, 90), 0, 1.0f);
        }
        dl->PopClipRect();
        text_at(dl, UiFont::Sans, 12.0f, ImVec2(c0.x + 10.0f, c0.y + 8.0f), kMuted, "Roof, top lip");
        text_at(dl, UiFont::Sans, 12.0f, ImVec2(c0.x + 10.0f, c1.y - 22.0f), kMuted, "Tongue, bottom lip");
        label_item(UiFont::Mono, 12.0f, kMuted, "Bake in UV mode puts it on the model", 0.0f, 16.0f);
        end_panel();
        return;
    }
    dl->AddConcavePolyFilled(rim.data(), (int)rim.size(), with_alpha(violet, 0.10f));
    for (size_t q = 0; q < sheet.quads.size(); q += 4) {
        float area = 0.0f;   // flipped, where a lip curls back under itself: red
        for (int c = 0; c < 4; c++) {
            const float *a = &sheet.uv[sheet.quads[q + c] * 2], *b = &sheet.uv[sheet.quads[q + (c + 1) % 4] * 2];
            area += a[0] * b[1] - a[1] * b[0];
        }
        if (area <= 0.0f) dl->AddQuadFilled(at(sheet.quads[q]), at(sheet.quads[q + 1]), at(sheet.quads[q + 2]), at(sheet.quads[q + 3]), IM_COL32(230, 40, 40, 120));
        dl->AddQuad(at(sheet.quads[q]), at(sheet.quads[q + 1]), at(sheet.quads[q + 2]), at(sheet.quads[q + 3]), with_alpha(violet, 0.45f), 1.0f);
    }
    float line_d = 8.0f;        // the loop under the pointer, by its nearest point
    uint32_t line_p = ~0u;
    for (size_t q = 0; q < sheet.quads.size(); q++) {   // the loops stand out from what joins them
        const uint32_t a = sheet.quads[q], b = sheet.quads[(q & ~(size_t)3) + ((q + 1) & 3)];
        const int row = sheet.name[a].row;
        if (row <= 0 || sheet.name[b].row != row) continue;
        const ImVec2 p = at(a), q1 = at(b);
        dl->AddLine(p, q1, violet, 1.5f);
        const float dx = q1.x - p.x, dy = q1.y - p.y;
        const float f = std::max(0.0f, std::min(1.0f, ((mp.x - p.x) * dx + (mp.y - p.y) * dy) / std::max(1e-6f, dx * dx + dy * dy)));
        const float d = std::hypot(mp.x - p.x - f * dx, mp.y - p.y - f * dy);
        if (hov && d < line_d) { line_d = d; line_p = f < 0.5f ? a : b; }
    }
    dl->AddLine(ImVec2(mid.x, mid.y - hi * k), ImVec2(mid.x, mid.y - lo * k), IM_COL32(235, 235, 245, 170), 1.5f);
    for (size_t i = 1; i < sheet.middle.size(); i++) dl->AddLine(at(sheet.middle[i - 1]), at(sheet.middle[i]), side_col, 2.5f);
    dl->AddPolyline(rim.data(), (int)rim.size(), violet, ImDrawFlags_Closed, 2.5f);
    float best = 14.0f;
    ImVec2 lit;
    uint32_t over = ~0u;   // the point under the pointer
    const uint32_t side_v = laid.top.front();
    auto is_handle = [&](uint32_t i) { return sheet.name[i].row > 0 && sheet.name[i].v == side_v; };
    for (uint32_t i = 0; i < sheet.id.size(); i++) {
        const uint32_t v = sheet.id[i];
        if (i == nt || i == nt + nb - 1) continue;   // the top lip's ends again
        const ImVec2 p = at(i);
        const float d = std::hypot(mp.x - p.x, mp.y - p.y);
        if (hov && d < best) { best = d; st.mouth_lit = v; lit = p; over = i; }
        if (v == ~0u) {   // a loop's points on the mouth middle are its handles
            const bool handle = is_handle(i);
            dl->AddCircleFilled(p, handle ? 4.5f : 2.5f, handle ? side_col : violet);
            continue;
        }
        const bool is_mid = i == laid.top_mid || i == nt + laid.bottom_mid;
        const bool is_side = lips.picked && (v == lips.top.front() || v == lips.top.back());
        dl->AddCircleFilled(p, is_side ? 5.5f : is_mid ? 4.5f : 3.0f, is_side ? side_col : is_mid ? IM_COL32(255, 255, 255, 255) : violet);
        if (!hov && v == st.mouth_point) dl->AddCircle(p, 8.5f, IM_COL32(0, 255, 65, 255), 0, 2.0f);
    }
    // Inside: the point held (else pointed at) and its twin, ringed. On the lips: a pick.
    // Between a loop's points, or on its handle: the whole loop, to slide.
    bool loop = false;
    if (over != ~0u && is_handle(over)) loop = true;
    else if (line_p != ~0u && best > 6.0f) { loop = true; over = line_p; st.mouth_lit = ~0u; }
    if (hov && !drag.on && over != ~0u && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        if (loop) {
            drag = {};
            drag.on = drag.loop = true;
            drag.p = sheet.name[over];
            drag.from = mp;
            float u = 0.0f, v = 0.0f;
            const size_t i = (size_t)(std::find(sheet.from.begin(), sheet.from.end(), drag.p.v) - sheet.from.begin());
            if (i < sheet.from.size()) sheet.loop_point(i, work.loops[drag.p.row - 1], u, v);
            drag.off = ImVec2(mid.x + (drag.p.side > 0 ? -u : u) * k - mp.x, mid.y - v * k - mp.y);
        } else if (sheet.name[over].v != ~0u) {
            drag = {};
            drag.on = true;
            drag.p = sheet.name[over];
            drag.from = mp;
            drag.off = ImVec2(lit.x - mp.x, lit.y - mp.y);
        } else if (const char* why = retopo_mouth_pick_side(st, st.mouth_lit)) say(why);
    }
    if (drag.on) st.mouth_lit = ~0u;
    const MouthSheet::Name ring = drag.on ? drag.p : over != ~0u ? sheet.name[over] : MouthSheet::Name{};
    if (ring.v != ~0u && (drag.on ? drag.loop : loop)) {
        for (size_t q = 0; q < sheet.quads.size(); q++) {
            const uint32_t a = sheet.quads[q], b = sheet.quads[(q & ~(size_t)3) + ((q + 1) & 3)];
            if (sheet.name[a].row == ring.row && sheet.name[b].row == ring.row) dl->AddLine(at(a), at(b), IM_COL32(0, 255, 65, 255), 2.5f);
        }
    } else if (ring.v != ~0u) {
        for (uint32_t i = n_lip; i < sheet.id.size(); i++)
            if (same(sheet.name[i], ring)) dl->AddCircle(at(i), 6.5f, IM_COL32(0, 255, 65, sheet.name[i].side == ring.side ? 255 : 130), 0, 2.0f);
    } else if (over != ~0u) dl->AddCircle(lit, 8.5f, IM_COL32(0, 255, 65, 255), 0, 2.0f);
    text_at(dl, UiFont::Sans, 12.0f, ImVec2(c0.x + 10.0f, c0.y + 8.0f), kMuted, "Top lip");
    text_at(dl, UiFont::Sans, 12.0f, ImVec2(c0.x + 10.0f, c1.y - 22.0f), kMuted, "Bottom lip");
    text_at(dl, UiFont::Mono, 11.0f, ImVec2(mid.x + 8.0f, c0.y + 8.0f), kMuted, "x = 0");
    char ro[112];
    std::snprintf(ro, sizeof ro, lips.picked ? "top %u, bottom %u, loops %d" : "top %u, bottom %u, loops %d. Click the side point, here or on the model",
                  (uint32_t)lips.top.size(), (uint32_t)lips.bottom.size(), (int)work.loops.size());
    label_item(UiFont::Mono, 12.0f, kMuted, ro, 0.0f, 16.0f);
    end_panel();
}

// UV mode's dock, in the retopo dock's spot and with its window manners (only one of the
// two is ever up): the layout in a square (double-click it for the big view, below), its
// readout and buttons, the meshes, then Bake. The square shows the active mesh's islands
// and, faded, the other selected meshes': an atlas once they're packed together, a pile
// to Re-pack until then. The mesh list picks them (click; Ctrl+click adds one), and the
// active mesh's row folds out its islands: hover lights one on the model and in the
// square, click opens its readout (share of the square, texel density).
void draw_uv_dock(InputState& input, RetopoState& st, UvMeshRow* rows, int nrows, int win_w, int win_h) {
    st.uv_hover = ~0u;
    static uint32_t last_hover = ~0u;   // last frame's, for drawing before this frame's is known
    // The big view: open, how far it has flown out of the dock (0..1), and where it looks.
    static bool big = false;
    static float big_a = 0.0f, big_zoom = 1.0f;
    static ImVec2 big_c(0.5f, 0.5f), dock_o;
    static float dock_side = 0.0f;
    // The frame it opened on: that frame's click is the double-click's second half, which
    // the big view mustn't read as a click outside (without motion it's already centred).
    static int big_frame = -1;
    // The big view's picked islands (Ctrl+click adds and drops them; any mesh shown), and
    // a drag of them: pressed, and whether it has moved yet (a click that doesn't move is
    // a pick, not an undo step).
    struct Pick { RetopoState* st; uint32_t isl; };
    static std::vector<Pick> picked;
    static bool drag_armed = false, drag_on = false;
    static ImVec2 drag_from;
    static Pick press{nullptr, ~0u};   // a plain press on a picked island: just it, if no drag follows
    auto is_picked = [&](const RetopoState* t, uint32_t isl) {
        for (const Pick& q : picked) if (q.st == t && q.isl == isl) return true;
        return false;
    };
    static Pick over{nullptr, ~0u};   // the island under the pointer in the small square, whoever's it is
    static Pick over_big{nullptr, ~0u};   // ...and in the big view, a frame ago (it's drawn after the pin key is read)
    over = Pick{nullptr, ~0u};
    // Pins islands, or takes the pins out: one undo step per mesh.
    auto set_pins = [&](const std::vector<Pick>& which, bool on) {
        std::vector<RetopoState*> done;
        for (const Pick& q : which) {
            UvLayout& l = q.st->uv;
            if (q.isl >= l.charts || l.pinned(q.isl) == on) continue;
            if (std::find(done.begin(), done.end(), q.st) == done.end()) { q.st->checkpoint(); done.push_back(q.st); }
            l.pins.resize(l.charts, 0);
            l.pins[q.isl] = on;
        }
    };
    const float bh = 30.0f, gap = 6.0f, row_h = 36.0f, sub_h = 30.0f, kIn = 8.0f;
    const float min_w = (g_dos ? 320.0f : 260.0f) + 20.0f;
    const float top = g_cmd_bottom + 12.0f;
    const float bottom = (g_status_top > top ? g_status_top : (float)win_h - kEdge) - 12.0f;
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::SetNextWindowPos(ImVec2((float)win_w - kEdge, top), ImGuiCond_FirstUseEver, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(min_w + 60.0f, std::max(420.0f, std::min(760.0f, bottom - top))),
                             ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(min_w, 300.0f), ImVec2((float)win_w, (float)win_h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(gap, gap));
    ImGui::PushStyleColor(ImGuiCol_ResizeGrip, IM_COL32(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ResizeGripHovered, with_alpha(kAccent, 0.6f));
    ImGui::PushStyleColor(ImGuiCol_ResizeGripActive, kAccent);
    const bool shown_win = ImGui::Begin("##UvDock", nullptr, flags);
    ImGui::PopStyleColor(3);
    if (!shown_win) { end_panel(); return; }
    window_panel(14.0f);
    {   // A shrinking app window must not strand it off screen.
        const ImVec2 p = ImGui::GetWindowPos(), sz = ImGui::GetWindowSize();
        const ImVec2 c(std::max(0.0f, std::min(p.x, (float)win_w - sz.x)),
                       std::max(0.0f, std::min(p.y, (float)win_h - sz.y)));
        if (c.x != p.x || c.y != p.y) ImGui::SetWindowPos(c);
    }
    auto tip = [](const char* t) {
        if (ImGui::IsItemHovered())
            tooltip(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), TipSide::Left, t, nullptr);
    };
    const float w = ImGui::GetContentRegionAvail().x;
    const RetopoMesh& rm = st.result;
    UvLayout& L = st.uv;
    // Hashing the corner lists is a few microseconds for a retopo mesh: cheaper than
    // trusting every edit to say it changed the faces.
    const bool have = st.built && !L.empty() && L.fits(rm);
    const bool fresh = have && L.key == uv_topology_key(rm);
    if (!have || st.uv_sel >= L.charts) st.uv_sel = ~0u;
    if (have && L.names.size() < L.charts) L.names.resize(L.charts);
    const bool baking = st.bake.running();   // the active mesh stays put until it's done

    // What the square shows: the other selected meshes with a layout first (drawn under),
    // the active mesh last (on top, and the first to take hover and clicks).
    struct Shown { UvMeshRow* r; bool fresh; };
    static std::vector<Shown> shown;
    shown.clear();
    bool any_built = false;
    UvMeshRow* act_row = nullptr;
    for (int i = 0; i < nrows; i++) {
        UvMeshRow& r = rows[i];
        if (r.active) act_row = &r;
        if (!(r.active || r.selected) || !r.st->built) continue;
        any_built = true;
        const UvLayout& l = r.st->uv;
        if (r.active || l.empty() || !l.fits(r.st->result)) continue;
        shown.push_back({&r, l.key == uv_topology_key(r.st->result)});
    }
    if (have && act_row) shown.push_back({act_row, fresh});
    const bool many = shown.size() > 1;
    bool any_fresh = false;
    for (const Shown& s : shown) any_fresh |= s.fresh;
    // The other meshes keep no island picked once the active one is someone else.
    for (int i = 0; i < nrows; i++)
        if (!rows[i].active && rows[i].id != input.uv_focus) rows[i].st->uv_sel = ~0u;
    // Picks on a mesh that left the square, or an island its layout no longer has, go.
    picked.erase(std::remove_if(picked.begin(), picked.end(), [&](const Pick& q) {
        for (const Shown& sh : shown) if (sh.r->st == q.st) return q.isl >= q.st->uv.charts;
        return true;
    }), picked.end());

    // Per island of the active mesh: faces, area in the square and on the mesh (for the
    // open row's readout).
    static std::vector<uint32_t> isl_faces;
    static std::vector<double> isl_uv, isl_3d;
    double uv_sum = 0.0, d3_sum = 0.0;
    if (have) {
        isl_faces.assign(L.charts, 0);
        isl_uv.assign(L.charts, 0.0);
        isl_3d.assign(L.charts, 0.0);
        const RetopoMesh& rm = uv_whole(st);   // with the mouth
        for (uint32_t f = 0; f < rm.face_count(); f++) {
            const uint32_t isl = L.face_chart[f];
            if (isl >= L.charts) continue;
            const uint32_t o = rm.face_off[f], n = rm.face_size(f);
            double a2 = 0.0;
            Vec3 cr;
            for (uint32_t j = 0; j < n; j++) {
                const uint32_t p = o + j, q = o + (j + 1) % n;
                a2 += (double)L.uv[2 * p] * L.uv[2 * q + 1] - (double)L.uv[2 * q] * L.uv[2 * p + 1];
                cr += rm.v[rm.faces[p]].cross(rm.v[rm.faces[q]]);
            }
            isl_faces[isl]++;
            isl_uv[isl] += std::fabs(a2) * 0.5;
            isl_3d[isl] += cr.length() * 0.5;
            uv_sum += std::fabs(a2) * 0.5;
            d3_sum += cr.length() * 0.5;
        }
    }

    // A click on an island: on the active mesh it's picked; on another shown mesh that
    // mesh becomes the active one (next frame), so its undo and bake are the ones in reach.
    auto pick_island = [&](UvMeshRow* r, uint32_t isl) {
        if (!r || r->active) { st.uv_sel = r ? isl : ~0u; return; }
        if (baking) return;
        st.uv_sel = ~0u;
        r->st->uv_sel = isl;
        input.uv_focus = r->id;
    };
    // Every shown layout into a square on screen; returns the island under `mouse` and
    // (hit) whose it is. The active mesh's draw bright, the others faded behind it.
    // The padding in UV units: its pixels at the active mesh's bake size (an atlas is
    // one texture, so the same for every mesh shown).
    const float pad_uv = (float)input.uv_padding / (float)std::max(1, st.bake.settings.resolution);
    const float edge_m = pad_uv * 0.5f;   // hand-moved islands keep their band inside the square
    auto draw_all = [&](ImDrawList* d, ImVec2 o, float side, float zoom, ImVec2 c, bool pick, ImVec2 mouse,
                        UvMeshRow*& hit, bool with_picks) -> uint32_t {
        uint32_t under = ~0u;
        hit = nullptr;
        static std::vector<uint8_t> mask;
        for (const Shown& s : shown) {
            RetopoState& t = *s.r->st;
            const bool a = s.r->active;
            const float k = (s.fresh ? 1.0f : 0.35f) * (a || !many ? 1.0f : 0.5f);
            bool any = false;
            if (with_picks) {
                mask.assign(t.uv.charts, 0);
                for (const Pick& q : picked) if (q.st == &t) { mask[q.isl] = 1; any = true; }
            }
            const uint32_t u = draw_uv_islands(d, s.r->id, uv_whole(t), t.uv, o, side, zoom, c, k, t.uv_sel,
                                               a ? last_hover : ~0u, pick, mouse, any ? &mask : nullptr, pad_uv);
            if (u != ~0u) { under = u; hit = s.r; }
        }
        return under;
    };

    // The mesh list's rows, worked out first: the square takes whatever room they leave.
    static bool list_open = true, bake_open = true;
    static uint32_t open_id = 0;   // the mesh whose islands are folded out under its row
    const bool islands_out = have && act_row && open_id == act_row->id;
    const float detail_h = 2.0f * 16.0f + 6.0f;
    float list_full = 0.0f;
    for (int i = 0; i < nrows; i++) list_full += row_h + gap;
    if (islands_out) list_full += 2.0f * (ImGui::GetFrameHeight() + gap) + sub_h + gap + (float)L.charts * (sub_h + gap) + (st.uv_sel < L.charts ? detail_h : 0.0f);
    list_full = std::max(0.0f, list_full - gap);
    const float list_h = std::min(list_full, 4.0f * (row_h + gap) - gap);   // past four rows it scrolls
    // Unwrap, Re-pack, Clear seams and Export share a row when it's wide enough.
    const float w_btn = text_size(UiFont::Sans, 13.0f, "Unwrap").x + text_size(UiFont::Sans, 13.0f, "Re-pack").x
                      + text_size(UiFont::Sans, 13.0f, "Clear seams").x + 3.0f * 24.0f;
    const bool one_row = w_btn + bh + 3.0f * gap <= w;

    label_item(UiFont::SansSemibold, 13.0f, kText, "UV Layout", w, 18.0f);
    // What sits under the square: readout, buttons, the list's header and (open) its rows,
    // the bake's header and (open) its rows. The square takes the rest, up to the full width.
    // The bake's second row: Green down and the sizes, when they fit side by side.
    auto chip_w = [](const char* t) { return text_size(UiFont::Sans, 13.0f, t).x + 24.0f; };
    const bool gd_wrap = chip_w("Green down") + chip_w("512") + chip_w("1K") + chip_w("2K") + chip_w("4K")
                       + 4.0f * gap > w;
    const float bake_h = 20.0f + gap + (bake_open ? bh * (gd_wrap ? 4.0f : 3.0f) + ImGui::GetFrameHeight() + 16.0f
                                                    + gap * (gd_wrap ? 6.0f : 5.0f) : 0.0f);
    const float big_btn = kExportBtn;   // Export model and textures, at the dock's bottom right
    const float below = 18.0f + bh + (one_row ? 0.0f : bh + gap) + 20.0f + (list_open ? list_h + gap : 0.0f)
                      + bake_h + big_btn + gap * 5.0f;
    const float side = std::max(80.0f, std::min(w, ImGui::GetContentRegionAvail().y - below));
    const ImVec2 o0 = ImGui::GetCursorScreenPos();
    const ImVec2 sq0(o0.x + std::floor((w - side) * 0.5f), o0.y), sq1(sq0.x + side, sq0.y + side);
    dock_o = sq0;
    dock_side = side;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // While the big view is out, the dock keeps an empty square where it came from.
    dl->AddRectFilled(sq0, sq1, IM_COL32(0, 0, 0, 70), g_dos ? 0.0f : rad(4.0f));
    ImGui::SetCursorScreenPos(sq0);
    ImGui::InvisibleButton("##uvsquare", ImVec2(side, side));
    const bool sq_hov = ImGui::IsItemHovered() && !shown.empty() && !big;
    if (!shown.empty() && big_a <= 0.0f) {
        const ImVec2 m = ImGui::GetIO().MousePos;
        UvMeshRow* hit = nullptr;
        const uint32_t under = draw_all(dl, sq0, side, 1.0f, ImVec2(0.5f, 0.5f), sq_hov, m, hit, false);
        if (sq_hov) {
            if (hit && hit->active) st.uv_hover = under;
            if (hit && under != ~0u) over = Pick{hit->st, under};
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                big = true;
                big_frame = ImGui::GetFrameCount();
                big_zoom = 1.0f;
                big_c = ImVec2(0.5f, 0.5f);
            } else if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                pick_island(hit, under);
            } else if (hit && under != ~0u && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                set_pins({Pick{hit->st, under}}, !hit->st->uv.pinned(under));
            }
            tooltip(sq0, sq1, TipSide::Left, "Double-click: look closer, move islands by hand. Right-click pins an island: Re-pack and Unwrap leave it there", nullptr);
        }
    }
    dl->AddRect(sq0, sq1, kDivider, g_dos ? 0.0f : rad(4.0f));
    if (!any_fresh) {
        const char* msg = !any_built ? "Build a retopo mesh in Retopo mode"
                        : have       ? "Out of date: the mesh changed"
                                     : "Not unwrapped yet";
        ImFont* fnt = F(UiFont::Sans);
        const ImVec2 ts = fnt ? fnt->CalcTextSizeA(12.0f, FLT_MAX, 0.0f, msg) : ImVec2(0, 0);
        dl->AddText(fnt, 12.0f, ImVec2(sq0.x + (side - ts.x) * 0.5f, sq0.y + (side - ts.y) * 0.5f), kMuted, msg);
    }

    // Seams painted since the unwrap: the layout still works, it just isn't cut there yet.
    static std::vector<uint32_t> seams;
    retopo_seam_edges(rm, seams);
    const size_t ns = seams.size() / 2;
    static std::vector<uint32_t> marks;   // marked, not cut yet
    retopo_mark_edges(rm, marks);
    const size_t nm = marks.size() / 2;
    const bool seams_moved = fresh && L.seam_key != uv_seam_key(rm);
    // Several meshes in the square: do they share it, or lie on top of each other?
    // Checked again only when one of them changed.
    static uint64_t ov_key = 0;
    static bool ov = false;
    if (many) {
        uint64_t k = 1469598103934665603ull;
        for (const Shown& s : shown) { k = (k ^ s.r->id) * 1099511628211ull; k = (k ^ s.r->st->rev) * 1099511628211ull; }
        if (drag_on) k = ov_key;   // not every frame of a drag
        if (k != ov_key) {
            ov_key = k;
            static std::vector<UvPackPart> ls;
            ls.clear();
            for (const Shown& s : shown) ls.push_back({&s.r->st->result, &s.r->st->uv});
            ov = uv_overlap(ls);
        }
    }
    char ro[96];
    bool loud = seams_moved || nm > 0;
    if (many) {
        uint32_t isl = 0;
        float used = 0.0f;
        for (const Shown& s : shown) { isl += s.r->st->uv.charts; used += s.r->st->uv.used; }
        if (ov) { std::snprintf(ro, sizeof ro, "%zu meshes overlap: Re-pack them", shown.size()); loud = true; }
        else std::snprintf(ro, sizeof ro, "%zu meshes \xC2\xB7 %u islands \xC2\xB7 %.0f%%", shown.size(), isl, used * 100.0f);
    }
    else if (nm) std::snprintf(ro, sizeof ro, "%zu edge%s marked: %s cuts, %s welds", nm, nm == 1 ? "" : "s",
                               input.key_label(KeyAction::UV_SEAM_CUT), input.key_label(KeyAction::UV_SEAM_WELD));
    else if (seams_moved) std::snprintf(ro, sizeof ro, "seams changed: Unwrap again");
    else if (fresh && !L.mouth_faces && retopo_mouth_pocket(rm).closed) { std::snprintf(ro, sizeof ro, "the mouth isn't in it: Re-pack"); loud = true; }
    else if (fresh && L.pin_count()) std::snprintf(ro, sizeof ro, "%u islands \xC2\xB7 %u pinned \xC2\xB7 %.0f%%", L.charts, L.pin_count(), L.used * 100.0f);
    else if (fresh) std::snprintf(ro, sizeof ro, "%u islands \xC2\xB7 %.0f%% \xC2\xB7 %zu seam edge%s", L.charts,
                                  L.used * 100.0f, ns, ns == 1 ? "" : "s");
    else if (st.built) std::snprintf(ro, sizeof ro, "%u faces \xC2\xB7 %zu seam edge%s", rm.face_count(), ns, ns == 1 ? "" : "s");
    else std::snprintf(ro, sizeof ro, "no retopo mesh");
    label_item(UiFont::Mono, 12.0f, loud ? kText : kMuted, ro, 0.0f, 18.0f);

    // Unwrap and Re-pack: the dock's and the big view's, the same requests.
    static char unwrap_tip[96], repack_tip[96];
    if (many) {
        std::snprintf(unwrap_tip, sizeof unwrap_tip, "Unwrap the %zu meshes shown into one square (an atlas)", shown.size());
        std::snprintf(repack_tip, sizeof repack_tip, "Pack the %zu meshes' islands into one square together, as they are", shown.size());
    } else {
        std::snprintf(unwrap_tip, sizeof unwrap_tip, "%s", any_built ? "Cut the retopo mesh into islands and lay them flat"
                                                                    : "Build a retopo mesh in Retopo mode first");
        std::snprintf(repack_tip, sizeof repack_tip, "%s", any_fresh ? "Pack the islands again, round the pinned ones (moved ones go too, unless pinned)"
                                                                    : "Unwrap first");
    }
    auto unwrap_buttons = [&]() {
        if (chip("Unwrap", false, bh, any_built && !baking)) input.uv_unwrap_requested = true;
        tip(unwrap_tip);
        ImGui::SameLine();
        if (chip("Re-pack", false, bh, any_fresh && !baking)) input.uv_repack_requested = true;
        tip(repack_tip);
    };
    const float x0 = ImGui::GetCursorPosX();
    unwrap_buttons();
    if (one_row) ImGui::SameLine();
    if (chip("Clear seams", false, bh, ns + nm > 0)) input.uv_seams_clear_requested = true;
    tip("Remove every painted seam (Ctrl+Z takes it back)");
    ImGui::SameLine();
    ImGui::SetCursorPosX(x0 + w - bh);
    BtnOpts o;
    o.look = Look::Bar; o.side = TipSide::Left; o.icon_px = 18.0f;
    o.tip = any_fresh ? "Export the UV map: a PNG of the layout, to paint over" : "Unwrap first: the UV map is the layout";
    o.enabled = any_fresh;
    if (icon_button("uvExport", Icon::CmdExport, bh, o)) {
        input.export_kind = InputState::ExportKind::UV_MAP;
        input.export_dialog_active = true;
    }

    // A section header: click folds it away (the square grows into the room).
    auto section = [&](const char* id, const char* label, bool& open) {
        const ImVec2 h0 = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton(id, ImVec2(w, 20.0f));
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) open = !open;
        if (ImGui::IsItemHovered())
            dl->AddRectFilled(h0, ImVec2(h0.x + w, h0.y + 20.0f), IM_COL32(255, 255, 255, 14), rad(4.0f));
        const float cy = h0.y + 10.0f, cx = h0.x + 8.0f;
        if (open) dl->AddTriangleFilled(ImVec2(cx - 4.0f, cy - 2.0f), ImVec2(cx + 4.0f, cy - 2.0f), ImVec2(cx, cy + 3.0f), kMuted);
        else      dl->AddTriangleFilled(ImVec2(cx - 2.0f, cy - 4.0f), ImVec2(cx - 2.0f, cy + 4.0f), ImVec2(cx + 3.0f, cy), kMuted);
        const ImVec2 ts = text_size(UiFont::SansSemibold, 13.0f, label);
        text_at(dl, UiFont::SansSemibold, 13.0f, ImVec2(h0.x + 18.0f, cy - ts.y * 0.5f), kText, label);
    };

    // ---- The meshes, newest on top as in the Meshes dock. Click shows one's layout,
    // Ctrl+click adds it to the square. The active one's arrow folds its islands out.
    char mhead[32];
    std::snprintf(mhead, sizeof mhead, "Meshes (%d)", nrows);
    section("##uvListHead", mhead, list_open);
    if (list_open && nrows > 0) {
        ImGui::BeginChild("##uvMeshes", ImVec2(w, std::max(row_h, list_h)), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
        ImDrawList* ldl = ImGui::GetWindowDrawList();
        const float row_w = w - (ImGui::GetScrollMaxY() > 0.0f ? ImGui::GetStyle().ScrollbarSize + 2.0f : 0.0f);
        const double mean = d3_sum > 0.0 ? uv_sum / d3_sum : 0.0;
        for (int ri = nrows - 1; ri >= 0; ri--) {
            UvMeshRow& r = rows[ri];
            const RetopoState& t = *r.st;
            ImGui::PushID((int)r.id);
            const ImVec2 r0 = ImGui::GetCursorScreenPos(), r1(r0.x + row_w, r0.y + row_h);
            const bool lay = t.built && !t.uv.empty() && t.uv.fits(t.result);
            const bool can_fold = r.active && have;
            // The fold arrow (the active mesh with islands only), then the name.
            const float aw = can_fold ? 22.0f : 0.0f;
            if (can_fold) {
                ImGui::SetCursorScreenPos(r0);
                ImGui::InvisibleButton("##fold", ImVec2(aw + kIn, row_h));
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) open_id = islands_out ? 0 : r.id;
                tip(islands_out ? "Fold its islands away" : "Show its islands");
                const bool ah = ImGui::IsItemHovered();
                const float cx = r0.x + kIn + 7.0f, cy = r0.y + row_h * 0.5f;
                const ImU32 ac = ah ? kText : kMuted;
                if (islands_out) ldl->AddTriangleFilled(ImVec2(cx - 5.0f, cy - 3.0f), ImVec2(cx + 5.0f, cy - 3.0f), ImVec2(cx, cy + 4.0f), ac);
                else             ldl->AddTriangleFilled(ImVec2(cx - 3.0f, cy - 5.0f), ImVec2(cx - 3.0f, cy + 5.0f), ImVec2(cx + 4.0f, cy), ac);
            }
            const ImVec2 n0(r0.x + aw + (can_fold ? kIn : 0.0f), r0.y);
            ImGui::SetCursorScreenPos(n0);
            ImGui::InvisibleButton("##row", ImVec2(r1.x - n0.x, row_h));
            const bool row_hov = ImGui::IsItemHovered();
            if (row_hov) ldl->AddRectFilled(r0, r1, IM_COL32(255, 255, 255, 14), rad(9.0f));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !baking) {
                input.mesh_layer_pick = r.id;
                input.mesh_layer_pick_add = ImGui::GetIO().KeyCtrl;
            }
            tip(baking ? "Baking: Stop it or let it finish before switching meshes"
                       : "Click shows its layout, Ctrl+click adds it to the square (Atlas, under Bake, takes every visible one)");
            char foot[32];
            if (!t.built) std::snprintf(foot, sizeof foot, "no retopo");
            else if (!lay) std::snprintf(foot, sizeof foot, "not unwrapped");
            else if (t.uv.key != uv_topology_key(t.result)) std::snprintf(foot, sizeof foot, "out of date");
            else if (t.uv.square.density != 1.0f) std::snprintf(foot, sizeof foot, "%gx \xC2\xB7 %u island%s", t.uv.square.density, t.uv.charts, t.uv.charts == 1 ? "" : "s");
            else std::snprintf(foot, sizeof foot, "%u island%s", t.uv.charts, t.uv.charts == 1 ? "" : "s");
            const UiFont nf = r.active ? UiFont::SansSemibold : UiFont::Sans;
            const ImVec2 ts = text_size(nf, 13.0f, r.shown), fs = text_size(UiFont::Mono, 11.0f, foot);
            const float tx = n0.x + (can_fold ? 2.0f : kIn);
            ldl->PushClipRect(ImVec2(tx, r0.y), ImVec2(r1.x - kIn - fs.x - 8.0f, r1.y), true);
            text_at(ldl, nf, 13.0f, ImVec2(tx, r0.y + (row_h - ts.y) * 0.5f), t.built ? kText : kMuted, r.shown);
            ldl->PopClipRect();
            text_at(ldl, UiFont::Mono, 11.0f, ImVec2(r1.x - kIn - fs.x, r0.y + (row_h - fs.y) * 0.5f), kMuted, foot);
            // Its colour: a strip down the row's left edge, the hue its islands and brackets wear.
            ldl->AddRectFilled(ImVec2(r0.x + 3.0f, r0.y + 7.0f), ImVec2(r0.x + 6.0f, r1.y - 7.0f),
                               uv_mesh_color(r.id, t.built ? 1.0f : 0.3f), rad(2.0f));
            if (r.active)        ui_skin_active_row(input, ldl, r0, r1, 9.0f);
            else if (r.selected) ldl->AddRect(r0, r1, with_alpha(kAccent, 0.45f), rad(9.0f), 0, 1.5f);
            ImGui::SetCursorScreenPos(ImVec2(r0.x, r1.y + gap));

            // Its islands, folded out: indented under it.
            if (r.active && islands_out) {
                const float ind = 18.0f;
            {   // Padding: the room kept between islands, in the bake's pixels, 2 to 16 in steps
                // of 2, at the top of the active mesh's islands (it spaces all of them). The band round each island shows it while the slider moves; let go and the
                // islands take it: a re-pack, or, on a layout arranged by hand, each island shrunk
                // round its own middle by the change, so the arrangement survives. One undo step
                // either way.
                static int pad_from = 4;
                int v = input.uv_padding;
                const ImVec2 pad0 = ImGui::GetCursorScreenPos();
                ImGui::SetCursorScreenPos(ImVec2(pad0.x + ind, pad0.y));
                ImGui::SetNextItemWidth(row_w - ind);
                ImGui::BeginDisabled(baking);
                if (ImGui::SliderInt("##uvPadding", &v, 2, 16, "padding %d px")) input.uv_padding = std::max(2, std::min(16, (v + 1) / 2 * 2));
                if (ImGui::IsItemActivated()) pad_from = input.uv_padding;
                const bool let_go = ImGui::IsItemDeactivated() && input.uv_padding != pad_from && any_fresh;
                ImGui::EndDisabled();
                tip("Space kept between islands so a bake doesn't bleed, in pixels of the bake size. Let go and the "
                    "islands make room: re-packed, or shrunk where they are if you've arranged them by hand");
                ImGui::SetCursorScreenPos(ImVec2(pad0.x, pad0.y + ImGui::GetFrameHeight() + gap));
                bool by_hand = false;   // any shown layout arranged by hand
                for (const Shown& sh : shown) by_hand |= sh.fresh && sh.r->st->uv.hand_placed;
                if (let_go && !by_hand) input.uv_repack_requested = true;
                if (let_go && by_hand && input.uv_padding > pad_from) {
                    // Each island shrinks by the padding's change across its longer side, round
                    // its own middle, so the gaps between them grow by about that much. A smaller
                    // padding leaves a hand arrangement alone: growing could run islands together.
                    const float d = (float)(input.uv_padding - pad_from) / (float)std::max(1, st.bake.settings.resolution);
                    for (const Shown& sh : shown) {
                        if (!sh.fresh) continue;
                        RetopoState& t = *sh.r->st;
                        const RetopoMesh& rm2 = uv_whole(t);
                        UvLayout& L2 = t.uv;
                        static std::vector<float> box;   // per island: lo u, lo v, hi u, hi v
                        if (L2.pin_count() == L2.charts) continue;
                        box.assign((size_t)L2.charts * 4, 0.0f);
                        for (uint32_t c = 0; c < L2.charts; c++) { box[4 * c] = box[4 * c + 1] = 1e30f; box[4 * c + 2] = box[4 * c + 3] = -1e30f; }
                        for (uint32_t f = 0; f < rm2.face_count(); f++) {
                            const uint32_t c = L2.face_chart[f];
                            if (c >= L2.charts) continue;
                            for (uint32_t j = rm2.face_off[f]; j < rm2.face_off[f + 1]; j++) {
                                float* b = &box[4 * c];
                                b[0] = std::min(b[0], L2.uv[2 * j]); b[1] = std::min(b[1], L2.uv[2 * j + 1]);
                                b[2] = std::max(b[2], L2.uv[2 * j]); b[3] = std::max(b[3], L2.uv[2 * j + 1]);
                            }
                        }
                        t.checkpoint();
                        for (uint32_t f = 0; f < rm2.face_count(); f++) {
                            const uint32_t c = L2.face_chart[f];
                            if (c >= L2.charts || L2.pinned(c)) continue;
                            const float* b = &box[4 * c];
                            const float ext = std::max(1e-6f, std::max(b[2] - b[0], b[3] - b[1]));
                            const float k = std::max(0.05f, (ext - d) / ext);
                            const float cu = (b[0] + b[2]) * 0.5f, cv = (b[1] + b[3]) * 0.5f;
                            for (uint32_t j = rm2.face_off[f]; j < rm2.face_off[f + 1]; j++) {
                                L2.uv[2 * j]     = cu + (L2.uv[2 * j] - cu) * k;
                                L2.uv[2 * j + 1] = cv + (L2.uv[2 * j + 1] - cv) * k;
                            }
                        }
                        L2.used = uv_used(rm2, L2);
                        t.rev++;
                    }
                }
            }
            {   // This mesh's share of an atlas: Density (pixels against the other meshes) and Floor (its smallest
                // island), see UvSquare. Either one packs the square again.
                const ImVec2 d0 = ImGui::GetCursorScreenPos();
                static const char* const lab[5] = {"1/4", "1/2", "1x", "2x", "4x"};
                const ImVec2 ls = text_size(UiFont::Sans, 13.0f, "Density");
                text_at(ldl, UiFont::Sans, 13.0f, ImVec2(d0.x + ind, d0.y + (sub_h - ls.y) * 0.5f), kMuted, "Density");
                const float lw = ls.x + 8.0f, cgap = 4.0f, cw = std::floor((row_w - ind - lw - 4.0f * cgap) / 5.0f);
                for (int i = 0; i < 5; i++) {
                    ImGui::SetCursorScreenPos(ImVec2(d0.x + ind + lw + (float)i * (cw + cgap), d0.y));
                    ImGui::PushID(i);
                    if (chip(lab[i], L.square.density == kUvDensities[i], sub_h, !baking, cw) && L.square.density != kUvDensities[i]) {
                        input.uv_density_to = kUvDensities[i];
                        input.uv_floor_to = L.square.floor_px;
                        input.uv_square_requested = true;
                    }
                    tip("Density: how many pixels this mesh gets against the others in the square, for its size. 2x: twice "
                        "as many across. It packs them all again (pinned islands stay)");
                    ImGui::PopID();
                }
                static int floor_v = 0;
                static bool floor_held = false;
                if (!floor_held) floor_v = L.square.floor_px;
                const ImVec2 f0(d0.x, d0.y + sub_h + gap);
                ImGui::SetCursorScreenPos(ImVec2(f0.x + ind, f0.y));
                ImGui::SetNextItemWidth(row_w - ind);
                ImGui::BeginDisabled(baking);
                if (ImGui::SliderInt("##uvFloor", &floor_v, 0, kUvFloorMax, floor_v ? "floor %d px" : "floor off"))
                    floor_v = std::max(0, std::min(kUvFloorMax, (floor_v + 2) / 4 * 4));
                floor_held = ImGui::IsItemActive();
                if (ImGui::IsItemDeactivated() && floor_v != L.square.floor_px) {
                    input.uv_density_to = L.square.density;
                    input.uv_floor_to = floor_v;
                    input.uv_square_requested = true;
                }
                ImGui::EndDisabled();
                tip("Floor: none of this mesh's islands gets shorter than this along its longer side, in pixels of the bake "
                    "size, however small it is next to the rest. Let go and the square is packed again");
                ImGui::SetCursorScreenPos(ImVec2(f0.x, f0.y + ImGui::GetFrameHeight() + gap));
            }
                for (uint32_t i = 0; i < L.charts; i++) {
                    ImGui::PushID((int)i);
                    const ImVec2 s0r = ImGui::GetCursorScreenPos();
                    const ImVec2 i0(s0r.x + ind, s0r.y);
                    const bool open = i == st.uv_sel;
                    const float rh = open ? sub_h + detail_h : sub_h;
                    const ImVec2 i1(r0.x + row_w, i0.y + rh);
                    ImGui::SetCursorScreenPos(i0);
                    ImGui::InvisibleButton("##isl", ImVec2(i1.x - i0.x, rh));
                    const bool ih = ImGui::IsItemHovered();
                    if (ih) {
                        ldl->AddRectFilled(i0, i1, IM_COL32(255, 255, 255, 14), rad(8.0f));
                        st.uv_hover = i;
                        const bool on_pin = ImGui::GetIO().MousePos.x >= i1.x - kIn - 18.0f && ImGui::GetIO().MousePos.y < i0.y + sub_h;
                        if (ImGui::IsItemClicked(ImGuiMouseButton_Right) || (on_pin && ImGui::IsItemClicked(ImGuiMouseButton_Left)))
                            set_pins({Pick{&st, i}}, !L.pinned(i));
                        else if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) st.uv_sel = open ? ~0u : i;
                        tip(on_pin ? "Pin (P): Re-pack and Unwrap leave it where it is, at its size (Unwrap: until its own seams change)"
                                   : "Click opens it, right-click pins it");
                    }
                    // Its pin at the right edge: faint on the row under the pointer, so it can be found.
                    if (L.pinned(i) || ih) draw_pin(ldl, ImVec2(i1.x - kIn - 6.0f, i0.y + sub_h * 0.5f), 13.0f, L.pinned(i) ? kText : with_alpha(kMuted, 0.5f), false);
                    char nm[48];
                    if (L.names[i].empty()) std::snprintf(nm, sizeof nm, "Island %u", i + 1);
                    else                    std::snprintf(nm, sizeof nm, "%s", L.names[i].c_str());
                    const float sw = 12.0f;
                    const ImVec2 sp(i0.x + kIn, i0.y + (sub_h - sw) * 0.5f);
                    ldl->AddRectFilled(sp, ImVec2(sp.x + sw, sp.y + sw), uv_island_shade(r.id, i, fresh ? 0.95f : 0.4f, L.pinned(i), open), rad(3.0f));
                    const ImVec2 ns2 = text_size(UiFont::Sans, 13.0f, nm);
                    text_at(ldl, UiFont::Sans, 13.0f, ImVec2(sp.x + sw + 8.0f, i0.y + (sub_h - ns2.y) * 0.5f), kText, nm);
                    // Folded over itself (the unwrap's flag): said in place of the face count.
                    const bool folded = i < L.needs_cut.size() && L.needs_cut[i];
                    char fc[24];
                    if (folded) std::snprintf(fc, sizeof fc, "folds: add a seam");
                    else        std::snprintf(fc, sizeof fc, "%u face%s", isl_faces[i], isl_faces[i] == 1 ? "" : "s");
                    const ImVec2 fcs = text_size(UiFont::Mono, 11.0f, fc);
                    text_at(ldl, UiFont::Mono, 11.0f, ImVec2(i1.x - kIn - 18.0f - fcs.x, i0.y + (sub_h - fcs.y) * 0.5f),
                            folded ? kAlert : kMuted, fc);
                    if (open) {
                        // Texel density: how big this island is in the square for its size on
                        // the mesh, against the layout as a whole (1x = average; 2x = twice
                        // the pixels across).
                        char l1[48], l2[48];
                        std::snprintf(l1, sizeof l1, "Share of the square: %.1f%%", isl_uv[i] * 100.0);
                        std::snprintf(l2, sizeof l2, "Texel density: %.2fx",
                                      mean > 0.0 && isl_3d[i] > 0.0 ? std::sqrt(isl_uv[i] / isl_3d[i] / mean) : 0.0);
                        text_at(ldl, UiFont::Mono, 12.0f, ImVec2(sp.x + sw + 8.0f, i0.y + sub_h - 2.0f), kMuted, l1);
                        text_at(ldl, UiFont::Mono, 12.0f, ImVec2(sp.x + sw + 8.0f, i0.y + sub_h + 14.0f), kMuted, l2);
                        ldl->AddRect(i0, i1, kAccent, rad(8.0f), 0, 2.0f);
                    }
                    if (ih || i == last_hover) ldl->AddRect(i0, i1, uv_island_shade(r.id, i, 1.0f, L.pinned(i), false), rad(8.0f), 0, 1.5f);
                    ImGui::SetCursorScreenPos(ImVec2(s0r.x, i1.y + gap));
                    ImGui::PopID();
                }
            }
            ImGui::PopID();
        }
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        ImGui::EndChild();
    }

    // ---- Bake (bake.h): the sculpt under the retopo mesh into textures on this layout.
    {
        BakeState& bk = st.bake;
        BakeSettings& bs = bk.settings;
        section("##uvBakeHead", "Bake", bake_open);
        const bool idle = !bk.running();
        if (bake_open) {
            // Which maps, and the normal map's green.
            if (chip("Normal", bs.normal, bh, idle)) bs.normal = !bs.normal;
            tip("Normal map: the sculpt's detail, in the retopo mesh's tangent space");
            ImGui::SameLine();
            if (chip("Colour", bs.color, bh, idle)) bs.color = !bs.color;
            tip("Colour map: the paint, every visible layer merged");
            ImGui::SameLine();
            // Color ID: only a sculpt with a paint layer named ColorID has one to bake.
            bool any_id = false;
            for (const Shown& s : shown) any_id = any_id || s.r->has_color_id;
            if (!many && act_row) any_id = act_row->has_color_id;
            if (chip("Color ID", bs.color_id && any_id, bh, idle && any_id)) bs.color_id = !bs.color_id;
            tip(any_id ? "Color ID map: the paint layer named ColorID alone, flat colours, no blending"
                       : "Name a paint layer ColorID (Paint mode) to bake a Color ID map from it");
            if (chip("Green down", bs.flip_green, bh, idle && bs.normal)) bs.flip_green = !bs.flip_green;
            tip("Normal map green flipped (DirectX style), for engines that read it that way. Off: green up");
            // Size.
            static const int sizes[4] = {512, 1024, 2048, 4096};
            static const char* size_lab[4] = {"512", "1K", "2K", "4K"};
            for (int i = 0; i < 4; i++) {
                if (i || !gd_wrap) ImGui::SameLine();
                if (chip(size_lab[i], bs.resolution == sizes[i], bh, idle)) bs.resolution = sizes[i];
                tip(i == 3 ? "4096 x 4096 (slow on big sculpts)" : "Texture size, in pixels a side");
            }
            // Reach: how far off the retopo surface a ray may find the sculpt.
            ImGui::SetNextItemWidth(w);
            ImGui::BeginDisabled(!idle);
            ImGui::SliderFloat("##bakeReach", &bs.reach, 0.1f, 4.0f, "reach %.1f edges");
            ImGui::EndDisabled();
            tip("How far either side of the retopo mesh the bake looks for the sculpt, in its edge lengths. "
                "Raise it where the bake says pixels found nothing; lower it if a nearby part bleeds in");
            // Go / progress, then the result's switches.
            const float x1 = ImGui::GetCursorPosX();
            if (idle) {
                // Atlas: every visible mesh with UVs into one square, shown together; Bake beside it then
                // offers the lot, lit until they've been baked as they lie.
                int laid = 0;
                for (int i = 0; i < nrows; i++) {
                    const RetopoState& t = *rows[i].st;
                    laid += *rows[i].visible && t.built && !t.uv.empty() && t.uv.fits(t.result) && t.uv.key == uv_topology_key(t.result);
                }
                if (chip("Atlas", false, bh, laid > 1)) input.uv_atlas_requested = true;
                tip(laid > 1 ? "Pack every visible mesh's islands into one square (pinned ones stay put), to bake them all onto one texture"
                             : "One square for several meshes: needs two or more visible ones, unwrapped");
                ImGui::SameLine();
                const bool can = fresh && (bs.normal || bs.color || (bs.color_id && any_id));
                char go[32];
                if (many) std::snprintf(go, sizeof go, "Bake %zu meshes", shown.size());
                else      std::snprintf(go, sizeof go, "%s", bk.res().empty() ? "Bake" : "Bake again");
                if (chip(go, many && !ov && can && !(bk.fresh && bk.res().parts.size() == shown.size()), bh, can)) input.uv_bake_requested = true;
                tip(!st.built ? "Build a retopo mesh in Retopo mode first"
                    : !fresh  ? "Unwrap first: the bake goes onto the UV layout"
                    : !(bs.normal || bs.color || (bs.color_id && any_id)) ? "Pick a map to bake"
                    : many    ? "Bake every mesh shown into one set of maps, one after another, each from its own sculpt only"
                              : "Bake the active mesh's sculpt under its retopo mesh into these maps");
            } else {
                // A bar in the button's place: how far, and what it's doing.
                const float pw = std::max(80.0f, w - 70.0f - gap);
                const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + pw, p0.y + bh);
                ImGui::Dummy(ImVec2(pw, bh));
                dl->AddRectFilled(p0, p1, IM_COL32(0, 0, 0, 70), rad(8.0f));
                const float f = std::max(0.0f, std::min(1.0f, bake_progress(bk)));
                if (f > 0.0f) dl->AddRectFilled(p0, ImVec2(p0.x + std::max(8.0f, pw * f), p1.y), with_alpha(kAccent, 0.55f), rad(8.0f));
                dl->AddRect(p0, p1, kBorder, rad(8.0f));
                char lab[64];
                std::snprintf(lab, sizeof lab, "%s %.0f%%", bake_phase(bk), f * 100.0f);
                const ImVec2 ls = text_size(UiFont::Sans, 12.0f, lab);
                text_at(dl, UiFont::Sans, 12.0f, ImVec2(p0.x + (pw - ls.x) * 0.5f, p0.y + (bh - ls.y) * 0.5f), kText, lab);
                ImGui::SameLine();
                if (chip("Stop", false, bh)) input.uv_bake_cancel_requested = true;
            }
            if (idle) {
                ImGui::SameLine();
                if (chip("Preview", bk.preview, bh, !bk.res().empty())) bk.preview = !bk.preview;
                tip(bk.res().empty() ? "Bake first" : "Show the retopo mesh wearing the bake, in place of the sculpt (every mesh of an atlas)");
            }
            (void)x1;
            // Readout: what the last bake was, and whether it still fits the mesh.
            char ro2[96];
            const BakeResult& r = bk.res();
            if (!idle) std::snprintf(ro2, sizeof ro2, "baking at %dpx: orbit away, it keeps going", bs.resolution);
            else if (r.empty()) std::snprintf(ro2, sizeof ro2, "not baked yet");
            else if (!bk.fresh) std::snprintf(ro2, sizeof ro2, "out of date: the mesh changed, bake again");
            else if (r.overlap > 0.005f) std::snprintf(ro2, sizeof ro2, "%zu meshes overlap in it: Re-pack, bake again", r.parts.size());
            else if (r.parts.size() > 1) std::snprintf(ro2, sizeof ro2, "%zu-mesh atlas \xC2\xB7 %dpx \xC2\xB7 %.1f s%s", r.parts.size(), r.res,
                                                       r.ms / 1000.0, r.missed > 0.0005f ? " \xC2\xB7 some found no sculpt" : "");
            else if (r.missed > 0.0005f) std::snprintf(ro2, sizeof ro2, "%dpx \xC2\xB7 %.1f s \xC2\xB7 %.1f%% found no sculpt", r.res, r.ms / 1000.0, r.missed * 100.0f);
            else std::snprintf(ro2, sizeof ro2, "%dpx \xC2\xB7 %.1f s \xC2\xB7 %s%s%s", r.res, r.ms / 1000.0,
                               r.has_normal ? "normal" : "", r.has_color ? (r.has_normal ? " + colour" : "colour") : "",
                               r.has_id ? (r.has_normal || r.has_color ? " + ID" : "ID") : "");
            label_item(UiFont::Mono, 12.0f, idle && !r.empty() && (!bk.fresh || r.missed > 0.02f || r.overlap > 0.005f) ? kText : kMuted, ro2, 0.0f, 16.0f);
        }
    }

    // Export model and textures: big, at the bottom right, the end of the workflow.
    {
        const float bs = big_btn;
        const float y_end = ImGui::GetWindowHeight() - ImGui::GetStyle().WindowPadding.y - bs * g_k;
        if (ImGui::GetCursorPosY() < y_end) ImGui::SetCursorPosY(y_end);
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - bs * g_k);
        BtnOpts eo;
        eo.look = Look::Bar; eo.side = TipSide::Left; eo.icon_px = kExportIcon;
        eo.icol = IM_COL32(245, 247, 252, 255);   // lighter than the skin's: it's the way out
        eo.enabled = any_built;
        eo.tip = any_built ? "Export model and textures: the retopo meshes shown (OBJ, STL or GLB) and their maps"
                           : "Build a retopo mesh in Retopo mode first";
        if (icon_button("uvExportAll", Icon::CmdExport, bs, eo)) {
            input.export_kind = InputState::ExportKind::UV_ASSETS;
            input.export_dialog_active = true;
        }
    }
    end_panel();

    // The pin key: the picked islands in the big view; else the one pointed at in the panel, else the one
    // picked (from the model too, retopo_frame). All of them pinned already: unpinned.
    if (input.uv_pin_requested && !drag_on) {
        std::vector<Pick> which;
        if (big && !picked.empty()) which = picked;
        else if (big) { for (const Shown& sh : shown) if (sh.r->st == over_big.st && over_big.isl < over_big.st->uv.charts) which.push_back(over_big); }
        else if (over.st) which.push_back(over);
        else if (have && st.uv_hover < L.charts) which.push_back({&st, st.uv_hover});
        else if (have && st.uv_sel < L.charts) which.push_back({&st, st.uv_sel});
        bool all = !which.empty();
        for (const Pick& q : which) all = all && q.st->uv.pinned(q.isl);
        set_pins(which, !all);
        if (which.empty()) std::snprintf(input.notification, sizeof input.notification, "Point at an island or pick one, then %s pins it", input.key_label(KeyAction::UV_PIN));
        else if (which.size() > 1) std::snprintf(input.notification, sizeof input.notification, "%zu islands %s", which.size(), all ? "unpinned" : "pinned");
        else {
            const Pick& q = which[0];
            const std::string n = q.isl < q.st->uv.names.size() && !q.st->uv.names[q.isl].empty() ? q.st->uv.names[q.isl] : "Island " + std::to_string(q.isl + 1);
            std::snprintf(input.notification, sizeof input.notification, "%s %s", n.c_str(), all ? "unpinned" : "pinned");
        }
        input.notification_timer = 1.5f;
    }
    input.uv_pin_requested = false;

    // The big view: the square flies out to the middle of the screen over a dimmed
    // backdrop. Scroll zooms round the pointer, the middle button pans, left-drag moves
    // an island (one undo step a drag; dragging another mesh's makes that one active, so
    // Ctrl+Z reaches it); Unwrap and Re-pack sit under it. Esc or a click outside sends
    // it back. While it's out nothing reaches the model (the backdrop is an ImGui window,
    // so the app sees ImGui wanting the mouse), and key_callback hands Esc to it.
    if (big && (shown.empty() || input.uv_preview_esc)) big = false;
    input.uv_preview_esc = false;
    const float dt = ImGui::GetIO().DeltaTime;
    if (!g_motion) big_a = big ? 1.0f : 0.0f;
    else           big_a = std::max(0.0f, std::min(1.0f, big_a + (big ? dt : -dt) / 0.2f));
    if (big_a > 0.0f && big_a < 1.0f) input.wake_requested = true;   // frames until it lands
    ImGuiIO& io = ImGui::GetIO();
    // A drag ends with the button, or if the view went away under it.
    if (drag_armed && (!io.MouseDown[ImGuiMouseButton_Left] || !big)) {
        if (drag_on) {   // moved islands are unsaved work (and a stale bake)
            std::vector<RetopoState*> done;
            for (const Pick& q : picked)
                if (std::find(done.begin(), done.end(), q.st) == done.end()) { q.st->rev++; done.push_back(q.st); }
        }
        else if (press.st) picked.assign(1, press);
        drag_armed = drag_on = false;
        press = Pick{nullptr, ~0u};
    }
    if (!big) { picked.clear(); over_big = Pick{nullptr, ~0u}; }
    if (big_a <= 0.0f || shown.empty()) { last_hover = st.uv_hover; return; }
    input.uv_preview_frame = ImGui::GetFrameCount();
    const float e = big_a * big_a * (3.0f - 2.0f * big_a);
    const float foot_h = bh + 14.0f;
    // Zooming in grows the view first, round the middle of the window, until it meets the
    // window's top and bottom (or sides); past that the layout zooms inside it. big_zoom is
    // the whole magnification over the view's opening size, bz the part inside the view.
    const float side_t = std::floor(std::min((float)win_w, (float)win_h - 60.0f - foot_h) * 0.8f);
    const float side_cap = std::floor(std::max(side_t, std::min((float)win_w - 20.0f, (float)win_h - foot_h - 20.0f)));
    const float side_z = std::floor(std::min(side_cap, side_t * big_zoom));
    const float bz = side_t * big_zoom / side_z;
    const ImVec2 p_t(std::floor(((float)win_w - side_z) * 0.5f), std::floor(((float)win_h - side_z - foot_h) * 0.5f));
    const float bs = dock_side + (side_z - dock_side) * e;
    const ImVec2 p(dock_o.x + (p_t.x - dock_o.x) * e, dock_o.y + (p_t.y - dock_o.y) * e);
    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2((float)win_w, (float)win_h));
    ImGui::SetNextWindowFocus();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::Begin("##UvBig", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                 ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
    ImGui::PopStyleVar(2);
    ImDrawList* bdl = ImGui::GetWindowDrawList();
    bdl->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2((float)win_w, (float)win_h), IM_COL32(0, 0, 0, (int)(140.0f * e)));
    const float pad = 10.0f * e, foot = foot_h * e;
    const ImVec2 panel0(p.x - pad, p.y - pad), panel1(p.x + bs + pad, p.y + bs + pad + foot);
    panel_bg(bdl, panel0, panel1, 14.0f);
    bdl->AddRectFilled(p, ImVec2(p.x + bs, p.y + bs), IM_COL32(0, 0, 0, 70), g_dos ? 0.0f : rad(4.0f));
    const ImVec2 m = io.MousePos;
    const bool inside = m.x >= p.x && m.y >= p.y && m.x < p.x + bs && m.y < p.y + bs;
    const bool on_panel = m.x >= panel0.x && m.y >= panel0.y && m.x < panel1.x && m.y < panel1.y;
    if (big) {
        const float mx = p.x + bs * 0.5f, my = p.y + bs * 0.5f;
        if (inside && io.MouseWheel != 0.0f) {
            // Zoom round the pointer: the UV point under it stays under it.
            // While the view is still growing the whole square stays in it, centred.
            const float s0 = bs * bz;
            const ImVec2 u(big_c.x + (m.x - mx) / s0, big_c.y - (m.y - my) / s0);
            big_zoom = std::max(1.0f, std::min(50.0f * side_cap / side_t, big_zoom * std::pow(1.2f, io.MouseWheel)));
            const float s1 = side_t * big_zoom;
            if (s1 <= side_cap) big_c = ImVec2(0.5f, 0.5f);
            else big_c = ImVec2(u.x - (m.x - mx) / s1, u.y + (m.y - my) / s1);
        }
        if (ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
            big_c.x -= io.MouseDelta.x / (bs * bz);
            big_c.y += io.MouseDelta.y / (bs * bz);
        }
    }
    bdl->PushClipRect(p, ImVec2(p.x + bs, p.y + bs), true);
    {   // The texture's square, with a faint eighths grid, wherever the view has gone.
        const float s = bs * bz;
        const ImVec2 a(p.x + bs * 0.5f + (0.0f - big_c.x) * s, p.y + bs * 0.5f - (1.0f - big_c.y) * s);
        for (int i = 1; i < 8; i++) {
            const float t = s * (float)i / 8.0f;
            bdl->AddLine(ImVec2(a.x + t, a.y), ImVec2(a.x + t, a.y + s), IM_COL32(255, 255, 255, 14));
            bdl->AddLine(ImVec2(a.x, a.y + t), ImVec2(a.x + s, a.y + t), IM_COL32(255, 255, 255, 14));
        }
        bdl->AddRect(a, ImVec2(a.x + s, a.y + s), kDivider);
    }
    UvMeshRow* hit = nullptr;
    const uint32_t under = draw_all(bdl, p, bs, bz, big_c, big && inside && !drag_on, m, hit, true);
    bdl->PopClipRect();
    bdl->AddRect(p, ImVec2(p.x + bs, p.y + bs), kDivider, g_dos ? 0.0f : rad(4.0f));
    if (big && ImGui::GetFrameCount() != big_frame) {
        if (inside && hit && hit->active) st.uv_hover = under;
        over_big = inside && hit && under != ~0u ? Pick{hit->st, under} : Pick{nullptr, ~0u};
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && inside && under == ~0u) {
            big_zoom = 1.0f;   // double-click on the empty square: the whole square again
            big_c = ImVec2(0.5f, 0.5f);
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            if (inside) {
                // Plain click: just that island (or, on one already picked, keep the set so
                // the drag takes them all); on nothing, none. Ctrl+click adds or drops one.
                const bool ctrl = io.KeyCtrl;
                const bool ok = hit && under != ~0u && (hit->active || !baking);
                if (!ok) {
                    if (!ctrl) { picked.clear(); pick_island(nullptr, ~0u); }
                } else if (ctrl && is_picked(hit->st, under)) {
                    picked.erase(std::remove_if(picked.begin(), picked.end(), [&](const Pick& q) {
                        return q.st == hit->st && q.isl == under; }), picked.end());
                    if (hit->st->uv_sel == under) hit->st->uv_sel = ~0u;
                } else {
                    if (!ctrl && is_picked(hit->st, under) && picked.size() > 1) press = Pick{hit->st, under};
                    if (!ctrl && !is_picked(hit->st, under)) picked.clear();
                    if (!is_picked(hit->st, under)) picked.push_back({hit->st, under});
                    pick_island(hit, under);
                    drag_armed = true;
                    drag_from = m;
                    drag_on = false;
                }
            } else if (!on_panel) {
                big = false;
            }
        }
    }
    // Moving the picked islands: the press armed it; past a few pixels they move together,
    // one undo step a drag (per mesh they're on). The set, padding band and all, stays inside the square
    // (anything past the edge would bake to nothing).
    if (drag_armed && big && !picked.empty()) {
        if (!drag_on && std::hypot(m.x - drag_from.x, m.y - drag_from.y) > 3.0f) {
            std::vector<RetopoState*> done;
            for (const Pick& q : picked)
                if (std::find(done.begin(), done.end(), q.st) == done.end()) { q.st->checkpoint(); q.st->uv.hand_placed = true; done.push_back(q.st); }
            drag_on = true;
        }
        if (drag_on && (io.MouseDelta.x != 0.0f || io.MouseDelta.y != 0.0f)) {
            float lo_u = 1e30f, lo_v = 1e30f, hi_u = -1e30f, hi_v = -1e30f;
            for (const Pick& q : picked) {
                const RetopoMesh& dm = uv_whole(*q.st);
                const UvLayout& dL = q.st->uv;
                for (uint32_t f = 0; f < dm.face_count(); f++) {
                    if (dL.face_chart[f] != q.isl) continue;
                    for (uint32_t j = dm.face_off[f]; j < dm.face_off[f + 1]; j++) {
                        lo_u = std::min(lo_u, dL.uv[2 * j]); hi_u = std::max(hi_u, dL.uv[2 * j]);
                        lo_v = std::min(lo_v, dL.uv[2 * j + 1]); hi_v = std::max(hi_v, dL.uv[2 * j + 1]);
                    }
                }
            }
            // The padding band stays in the square too (its outer edge, half the padding
            // past the islands), unless the set is too big for that.
            const float s = bs * bz;
            const float mu = std::min(edge_m, std::max(0.0f, (1.0f - (hi_u - lo_u)) * 0.5f));
            const float mv = std::min(edge_m, std::max(0.0f, (1.0f - (hi_v - lo_v)) * 0.5f));
            const float du = std::max(mu - lo_u, std::min(1.0f - mu - hi_u, io.MouseDelta.x / s));
            const float dv = std::max(mv - lo_v, std::min(1.0f - mv - hi_v, -io.MouseDelta.y / s));
            for (const Pick& q : picked) {
                const RetopoMesh& dm = uv_whole(*q.st);
                UvLayout& dL = q.st->uv;
                for (uint32_t f = 0; f < dm.face_count(); f++) {
                    if (dL.face_chart[f] != q.isl) continue;
                    for (uint32_t j = dm.face_off[f]; j < dm.face_off[f + 1]; j++) { dL.uv[2 * j] += du; dL.uv[2 * j + 1] += dv; }
                }
            }
        }
        input.wake_requested = true;
    }
    // Q / E turn the picked islands round the middle of the set, as Select mode spins
    // meshes: held, a quarter turn a second (E clockwise); with Shift, exactly a quarter
    // turn a press. Always a true rotation, never a mirror. One undo step a turn (per
    // mesh the islands are on), and the set stays in the square.
    {
        struct Corner { UvLayout* L; uint32_t j; float u, v; };
        static std::vector<Corner> from;
        static std::vector<RetopoState*> turning;
        static float ang = 0.0f;
        static ImVec2 pivot;
        const bool qd = ImGui::IsKeyDown(ImGuiKey_Q), ed = ImGui::IsKeyDown(ImGuiKey_E);
        float step = 0.0f;
        if (big && !picked.empty() && !drag_on && !io.MouseDown[ImGuiMouseButton_Right]) {
            if (io.KeyShift) {
                if (ImGui::IsKeyPressed(ImGuiKey_Q, false)) step = 1.5707963f;
                if (ImGui::IsKeyPressed(ImGuiKey_E, false)) step = -1.5707963f;
            } else if (qd != ed) {
                step = (qd ? 1.0f : -1.0f) * 1.5707963f * std::min(io.DeltaTime, 0.1f);
            }
        }
        if (step != 0.0f && turning.empty()) {
            // The turn's start: the corners as they are, one undo step per mesh.
            from.clear();
            float lo_u = 1e30f, lo_v = 1e30f, hi_u = -1e30f, hi_v = -1e30f;
            for (const Pick& q : picked) {
                if (std::find(turning.begin(), turning.end(), q.st) == turning.end()) { q.st->checkpoint(); q.st->uv.hand_placed = true; turning.push_back(q.st); }
                const RetopoMesh& dm = uv_whole(*q.st);
                UvLayout& dL = q.st->uv;
                for (uint32_t f = 0; f < dm.face_count(); f++) {
                    if (dL.face_chart[f] != q.isl) continue;
                    for (uint32_t j = dm.face_off[f]; j < dm.face_off[f + 1]; j++) {
                        from.push_back({&dL, j, dL.uv[2 * j], dL.uv[2 * j + 1]});
                        lo_u = std::min(lo_u, dL.uv[2 * j]); hi_u = std::max(hi_u, dL.uv[2 * j]);
                        lo_v = std::min(lo_v, dL.uv[2 * j + 1]); hi_v = std::max(hi_v, dL.uv[2 * j + 1]);
                    }
                }
            }
            pivot = ImVec2((lo_u + hi_u) * 0.5f, (lo_v + hi_v) * 0.5f);
            ang = 0.0f;
        }
        if (step != 0.0f && !turning.empty()) {
            // From the start's corners each time, so a long turn doesn't drift; then
            // slid back inside the square if it now pokes out (when it fits at all).
            ang += step;
            const float cs = std::cos(ang), sn = std::sin(ang);
            float lo_u = 1e30f, lo_v = 1e30f, hi_u = -1e30f, hi_v = -1e30f;
            for (const Corner& c : from) {
                const float x = c.u - pivot.x, y = c.v - pivot.y;
                const float u = pivot.x + x * cs - y * sn, v = pivot.y + x * sn + y * cs;
                c.L->uv[2 * c.j] = u;
                c.L->uv[2 * c.j + 1] = v;
                lo_u = std::min(lo_u, u); hi_u = std::max(hi_u, u);
                lo_v = std::min(lo_v, v); hi_v = std::max(hi_v, v);
            }
            const float mu = std::min(edge_m, std::max(0.0f, (1.0f - (hi_u - lo_u)) * 0.5f));
            const float mv = std::min(edge_m, std::max(0.0f, (1.0f - (hi_v - lo_v)) * 0.5f));
            const float su = hi_u - lo_u > 1.0f ? 0.0f : lo_u < mu ? mu - lo_u : hi_u > 1.0f - mu ? 1.0f - mu - hi_u : 0.0f;
            const float sv = hi_v - lo_v > 1.0f ? 0.0f : lo_v < mv ? mv - lo_v : hi_v > 1.0f - mv ? 1.0f - mv - hi_v : 0.0f;
            if (su != 0.0f || sv != 0.0f)
                for (const Corner& c : from) { c.L->uv[2 * c.j] += su; c.L->uv[2 * c.j + 1] += sv; }
            input.wake_requested = true;
        }
        if (!turning.empty() && (!big || !(qd || ed))) {   // let go: the turn is done
            for (RetopoState* t : turning) t->rev++;
            turning.clear();
            from.clear();
        }
    }
    // Right-drag scales the picked islands round the middle of the set, as Select mode
    // scales meshes: right grows, left shrinks (exponential, so it feels the same at any
    // size). Pressing on an island that isn't picked picks just it; on nothing, the set
    // as it is. One undo step a drag (per mesh), and the set (with its band) never outgrows the square.
    {
        struct Corner { UvLayout* L; uint32_t j; float u, v; };
        static std::vector<Corner> from;
        static std::vector<RetopoState*> scaling;
        static bool armed = false;
        static Pick at_isl{nullptr, ~0u};   // the island it was pressed on: let go without moving, it's pinned
        static ImVec2 at, pivot;
        static float fit = 1.0f;   // the largest factor that still fits the square
        if (big && inside && !drag_armed && !ImGui::IsKeyDown(ImGuiKey_Q) && !ImGui::IsKeyDown(ImGuiKey_E)
            && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            if (hit && under != ~0u && (hit->active || !baking) && !is_picked(hit->st, under)) {
                picked.assign(1, Pick{hit->st, under});
                pick_island(hit, under);
            }
            armed = !picked.empty();
            at_isl = hit && under != ~0u && is_picked(hit->st, under) ? Pick{hit->st, under} : Pick{nullptr, ~0u};
            at = m;
        }
        if (armed && big && io.MouseDown[ImGuiMouseButton_Right]) {
            const float dx = m.x - at.x;
            if (scaling.empty() && std::fabs(dx) > 3.0f) {
                // The drag's start: the corners as they are, one undo step per mesh.
                from.clear();
                float lo_u = 1e30f, lo_v = 1e30f, hi_u = -1e30f, hi_v = -1e30f;
                for (const Pick& q : picked) {
                    if (std::find(scaling.begin(), scaling.end(), q.st) == scaling.end()) { q.st->checkpoint(); q.st->uv.hand_placed = true; scaling.push_back(q.st); }
                    const RetopoMesh& dm = uv_whole(*q.st);
                    UvLayout& dL = q.st->uv;
                    for (uint32_t f = 0; f < dm.face_count(); f++) {
                        if (dL.face_chart[f] != q.isl) continue;
                        for (uint32_t j = dm.face_off[f]; j < dm.face_off[f + 1]; j++) {
                            from.push_back({&dL, j, dL.uv[2 * j], dL.uv[2 * j + 1]});
                            lo_u = std::min(lo_u, dL.uv[2 * j]); hi_u = std::max(hi_u, dL.uv[2 * j]);
                            lo_v = std::min(lo_v, dL.uv[2 * j + 1]); hi_v = std::max(hi_v, dL.uv[2 * j + 1]);
                        }
                    }
                }
                pivot = ImVec2((lo_u + hi_u) * 0.5f, (lo_v + hi_v) * 0.5f);
                fit = (1.0f - 2.0f * edge_m) / std::max(1e-6f, std::max(hi_u - lo_u, hi_v - lo_v));
            }
            if (!scaling.empty() && io.MouseDelta.x != 0.0f) {
                // From the start's corners each time, so a long drag doesn't drift; then
                // slid back inside the square if it now pokes out.
                const float k = std::min(fit, std::exp(dx * 0.005f));
                float lo_u = 1e30f, lo_v = 1e30f, hi_u = -1e30f, hi_v = -1e30f;
                for (const Corner& c : from) {
                    const float u = pivot.x + (c.u - pivot.x) * k, v = pivot.y + (c.v - pivot.y) * k;
                    c.L->uv[2 * c.j] = u;
                    c.L->uv[2 * c.j + 1] = v;
                    lo_u = std::min(lo_u, u); hi_u = std::max(hi_u, u);
                    lo_v = std::min(lo_v, v); hi_v = std::max(hi_v, v);
                }
                const float su = lo_u < edge_m ? edge_m - lo_u : hi_u > 1.0f - edge_m ? 1.0f - edge_m - hi_u : 0.0f;
                const float sv = lo_v < edge_m ? edge_m - lo_v : hi_v > 1.0f - edge_m ? 1.0f - edge_m - hi_v : 0.0f;
                if (su != 0.0f || sv != 0.0f)
                    for (const Corner& c : from) { c.L->uv[2 * c.j] += su; c.L->uv[2 * c.j + 1] += sv; }
            }
            input.wake_requested = true;
        }
        if (armed && (!big || !io.MouseDown[ImGuiMouseButton_Right])) {   // let go: done
            if (big && scaling.empty() && at_isl.st && is_picked(at_isl.st, at_isl.isl)) set_pins(picked, !at_isl.st->uv.pinned(at_isl.isl));
            for (RetopoState* t : scaling) { t->uv.used = uv_used(uv_whole(*t), t->uv); t->rev++; }
            scaling.clear();
            from.clear();
            armed = false;
        }
    }
    if (e > 0.6f) {
        // Under the square: Unwrap and Re-pack, the island under the pointer (or the
        // zoom), then the keys.
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + bs + 8.0f));
        unwrap_buttons();
        const float bx = ImGui::GetItemRectMax().x + 14.0f;
        char left[96];
        if (hit && under != ~0u) {
            const UvLayout& hl = hit->st->uv;
            char isl[48];
            if (under < hl.names.size() && !hl.names[under].empty()) std::snprintf(isl, sizeof isl, "%s", hl.names[under].c_str());
            else std::snprintf(isl, sizeof isl, "Island %u", under + 1);
            if (many) std::snprintf(left, sizeof left, "%s \xC2\xB7 %s", isl, hit->shown);
            else      std::snprintf(left, sizeof left, "%s", isl);
        } else if (picked.size() > 1) std::snprintf(left, sizeof left, "%zu islands picked", picked.size());
        else std::snprintf(left, sizeof left, "%.0f%%", big_zoom * 100.0f);
        const char* keys = "Drag moves \xC2\xB7 Right-drag scales \xC2\xB7 Right-click or P pins \xC2\xB7 Ctrl+click adds \xC2\xB7 Q/E turn \xC2\xB7 Scroll zoom \xC2\xB7 Middle-drag pan \xC2\xB7 Esc back";
        const float ty = p.y + bs + 8.0f + (bh - 14.0f) * 0.5f;
        text_at(bdl, UiFont::SansSemibold, 12.0f, ImVec2(bx, ty), kText, left);
        const ImVec2 ks = text_size(UiFont::Sans, 12.0f, keys);
        if (p.x + bs - ks.x > bx + text_size(UiFont::SansSemibold, 12.0f, left).x + 12.0f)
            text_at(bdl, UiFont::Sans, 12.0f, ImVec2(p.x + bs - ks.x, ty), kMuted, keys);
    }
    ImGui::End();
    last_hover = st.uv_hover;
}

// Partial quad retopo's panel, by the masked part's box on screen (input.partial_rect, app_render.cpp): its quad
// size, Make quads, Clear mask, Cancel. Sculpt mode with the Mask brush is the whole tool; leaving Sculpt ends it.
void draw_partial_retopo_panel(InputState& input, int win_w, int win_h) {
    if (!input.partial_retopo) return;
    if (input.interaction_mode != InputState::InteractionMode::EDIT || input.paint_mode) {
        if (!input.partial_retopo_running) input.partial_retopo = false;
        return;
    }
    static ImVec2 size(290.0f, 130.0f);
    // Clear of the docks: the rail on the left, the Meshes / layers column on the right.
    const float left = 90.0f, right = win_w - 290.0f;
    ImVec2 p;
    if (input.partial_rect_ok) {
        const float* r = input.partial_rect;
        p = ImVec2(r[2] + 18.0f, 0.5f * (r[1] + r[3]) - 0.5f * size.y);     // right of the box, level with it
        if (p.x + size.x > right) p.x = r[0] - 18.0f - size.x;              // else its left
        if (p.x < left) {                                                   // else under it (or over it)
            p.x = 0.5f * (r[0] + r[2]) - 0.5f * size.x;
            p.y = r[3] + 14.0f;
            if (p.y + size.y > win_h - 8.0f) p.y = r[1] - 14.0f - size.y;
        }
    } else {
        p = ImVec2(0.5f * win_w - 0.5f * size.x, 90.0f);
    }
    p.x = std::max(left, std::min(p.x, right - size.x));
    p.y = std::max(70.0f, std::min(p.y, win_h - 8.0f - size.y));
    begin_panel("##partialRetopo", p, ImVec2(0, 0), ImVec2(10.0f, 8.0f), 6.0f, 12.0f);
    label_item(UiFont::SansSemibold, 13.0f, kText, "Partial quad retopo", 0.0f, 20.0f);
    const bool busy = input.partial_retopo_running;
    label_item(UiFont::Sans, 12.0f, kMuted,
               busy ? "Laying quads\xE2\x80\xA6" : input.partial_rect_ok ? "Masked part \xE2\x86\x92 new Retopo quads"
                                                                       : "Mask the part to lay as quads", 0.0f, 18.0f);
    char txt[48];
    std::snprintf(txt, sizeof txt, "Quad size: %.1f%%", input.partial_retopo_size);
    float wh = 0.0f;
    const float t = retopo_slider("##prsize", 210.0f, 26.0f, (input.partial_retopo_size - 1.0f) / 9.0f, txt,
                                  "How big the quads come out, as a share of the model's size (wheel steps it)",
                                  TipSide::Below, &wh, busy);
    if (t >= 0.0f) input.partial_retopo_size = 1.0f + std::round(t * 18.0f) * 0.5f;
    if (wh != 0.0f)
        input.partial_retopo_size = std::max(1.0f, std::min(10.0f, input.partial_retopo_size + (wh > 0.0f ? 0.5f : -0.5f)));
    ImGui::SameLine(0.0f, 6.0f);
    if (chip("Symmetric", input.partial_retopo_sym, 26.0f, !busy)) input.partial_retopo_sym = !input.partial_retopo_sym;
    if (ImGui::IsItemHovered())
        ui_set_tip("Mirrored across the middle: a part across it is cut there, one half laid and twinned onto the other");
    if (chip("Make quads", true, 28.0f, !busy && input.partial_rect_ok)) input.partial_retopo_requested = true;
    ImGui::SameLine(0.0f, 6.0f);
    if (chip("Clear mask", false, 28.0f, !busy && input.partial_rect_ok)) input.mask_clear_requested = true;
    ImGui::SameLine(0.0f, 6.0f);
    if (chip("Cancel", false, 28.0f, !busy)) {
        input.partial_retopo = false;
        input.enter_retopo_mode();
    }
    size = ImGui::GetWindowSize();
    end_panel();
}
