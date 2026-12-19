#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Brush-alpha (stamp) library. A flat, growable pool of grayscale bitmaps that
// modulate the brush falloff. Index 0 is always "Round" (no stamp — the classic
// radial brush); the rest are procedural built-ins plus any user-loaded images.
// The selected entry's `data` is uploaded to ComputeState::upload_alpha and sampled
// per-dab by the alpha-capable brushes (Draw, Mask, Paint — all others force the
// stamp off, see BrushStroke::set_alpha_dab). Shares the "pool" UI pattern with
// the insert-mesh shape picker.

struct AlphaEntry {
    std::string        name;
    uint32_t           w = 0, h = 0;
    std::vector<float> data;          // w*h, 0..1, row-major (empty when is_round)
    float              preview[256];  // 16x16 downsample for the toolbar swatch
    bool               is_round = false;
    // Decal: a colour image. rgba is w*h packed RGBA8 (R in the low byte), the colour
    // PREMULTIPLIED by the image's own alpha so bilinear sampling never drags in the
    // (often black) colour of see-through pixels; data is that alpha (all 1 without
    // one). The paint brush stamps these colours instead of the paint colour; every
    // other brush only sees data, as a plain stamp.
    std::vector<uint32_t> rgba;
    uint32_t           preview_rgb[256];  // 16x16 colours for the swatch (decals only)
    bool               own_alpha = false; // the image had transparency
    int                shape = 0;         // no own alpha: a plain alpha's index cuts its shape (0 = the full rectangle)
    bool is_decal() const { return !rgba.empty(); }
};

struct AlphaLibrary {
    std::vector<AlphaEntry> entries;

    // Builtin order: 0 Round, 1 Soft, 2 Ring, 3 Square, 4 Grunge. Clay ignores the
    // picker and always stamps Square (see the upload-on-change block in main.cpp).
    static constexpr int kSquareIndex = 3;

    // Populate index 0 (Round) + the procedural presets. Call once at startup.
    void init_builtins();

    // Load a bitmap (any stb-supported format) as a new appended entry. A grayscale
    // image is an alpha (its luminance); one with colour is a decal (see AlphaEntry).
    // Returns the new index, or -1 on failure. `display_name` labels it in the picker
    // (falls back to the filename).
    int load_custom(const char* path, const char* display_name = nullptr);

    int count() const { return (int)entries.size(); }
    const AlphaEntry& get(int i) const { return entries[(i >= 0 && i < count()) ? i : 0]; }
};

// Fill-bucket patterns: the same entry shape in a library of their own, built in code
// on first use (no files yet). Unlike stamps they TILE: data covers one period, and
// sampling wraps. A value picks between the two paint colours: 0 (black) = the main
// colour, 1 (white) = the secondary. Two entries have no bitmap: Solid (is_round, all
// main colour) and Gradient, which is not sampled but laid along a dragged A-to-B line.
constexpr int kFillSolid = 0, kFillGradient = 1;
const AlphaLibrary& fill_patterns();
