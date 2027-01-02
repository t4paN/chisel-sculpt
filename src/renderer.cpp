#include "renderer.h"
#include "part_source.h"
#include <string>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <unordered_set>

// Matcap Params UBO payload — byte-identical to the std140 `Params` block in the
// matcap shaders (two mat4 = 128 B, then the float tail). The first four floats fit
// the 144-byte block exactly; flat_shading opened a fifth 16-byte row, and the deselected
// tint fills the rest of it as three scalars (a vec3 would align to 16 and move it).
struct MatcapParamsGPU {
    float view[16];
    float proj[16];
    float facing_threshold;
    float obj_mask;
    float paint_visible;
    float matcap_contrast;
    float flat_shading;
    float obj_tint[3];   // deselected-object multiplier (InputState::unselected_tint)
};
static_assert(sizeof(MatcapParamsGPU) == 160, "matcap Params UBO must be 160 bytes (std140)");

// ---- Brush-cursor overlay Params UBOs (std140 at binding 63) ----
// The cursor ring, the footprint shadow disc and the centre crosshair each ride a
// std140 Params UBO on the gpu:: seam, exactly like matcap. Byte-identical to the
// `Params` block declared in the matching shaders below; pads make the std140
// offsets explicit. The overlay geometry itself is camera-independent (unit ring /
// unit disc / fixed crosshair), so it is built ONCE at init and only these UBOs
// change per frame.
struct CursorParamsGPU {        // ring
    float center[2];            // 0
    float screenSize[2];        // 8   (fills 0..15)
    float normal[3];   float radius;      // 16 (vec3 + scalar packed)
    float camRight[3]; float baseThick;   // 32
    float camUp[3];    float frontBoost;  // 48
    float camFwd[3];   float _pad0;       // 64
    float color[4];                       // 80
};
static_assert(sizeof(CursorParamsGPU) == 96, "cursor Params UBO must be 96 bytes (std140)");

struct ShadowParamsGPU {        // footprint disc
    float center[2];            // 0
    float radius;               // 8
    float _pad0;                // 12
    float screenSize[2];        // 16
    float _pad1[2];             // 24
    float color[4];             // 32
};
static_assert(sizeof(ShadowParamsGPU) == 48, "shadow Params UBO must be 48 bytes (std140)");

struct CrosshairParamsGPU {     // centre X
    float center[2];            // 0
    float screenSize[2];        // 8   (fills 0..15)
    float color[4];             // 16
};
static_assert(sizeof(CrosshairParamsGPU) == 32, "crosshair Params UBO must be 32 bytes (std140)");

// Debug-mesh edge overlay (wireframe) Params UBO — view/proj + the screen-space
// expansion inputs (std140 at binding 63). The overlay draws edges as expanded
// quads (see debug_vert_src), so it needs the viewport in pixels, the half-width
// to expand by, and a small NDC depth bias to pull the wires off the surface.
struct DebugParamsGPU {
    float view[16];
    float proj[16];
    float viewport[2];       // 128  framebuffer size in px
    float half_width_px;     // 136  line half-width (zoom-compensated)
    float depth_bias_ndc;    // 140  toward-viewer bias (replaces glPolygonOffset)
};
static_assert(sizeof(DebugParamsGPU) == 144, "debug Params UBO must be 144 bytes (std140)");

// Entity-id pick pass Params UBO — view/proj (constant across the pass) + the
// per-draw entity id (std140 at binding 63).
struct PickParamsGPU {
    float    view[16];     // 0
    float    proj[16];     // 64
    uint32_t entity_id;    // 128
    uint32_t _pad[3];      // 132 (round to 144)
};
static_assert(sizeof(PickParamsGPU) == 144, "pick Params UBO must be 144 bytes (std140)");

// Screen-buffer MRT pass Params UBO — just view/proj (std140 at binding 63).
struct ScreenParamsGPU {
    float view[16];
    float proj[16];
};
static_assert(sizeof(ScreenParamsGPU) == 128, "screen Params UBO must be 128 bytes (std140)");

// Unit-ring segment count (shared by ring + footprint disc geometry, built once).
static const int CURSOR_SEGS = 64;

// Create-or-grow an owned seam buffer to exactly `size` bytes and fill it with
// `data` (buffer-ownership migration). Same-size re-uploads keep the handle and
// just write_buffer; a size change releases + recreates (the WebGPU-correct path —
// no in-place resize). Callers that cache the handle must re-fetch after this.
static void ensure_buffer(gpu::Device& dev, gpu::Buffer& b,
                          const void* data, uint64_t size, gpu::Usage usage) {
    if (b.handle && b.size == size) gpu::write_buffer(dev, b, 0, data, size);
    else { gpu::release_buffer(b); b = gpu::create_buffer(dev, data, size, usage); }
}

// Full-mesh uploads stream through a small scratch instead of building whole interleaved
// copies first: at 15.4M verts those were ~0.5 GB of temporaries on top of the mesh, right
// at the peak of a level-up, and the 4 GB web heap aborted there (2026-11-23). Every
// backend copies write_buffer data at call time, so the scratch can be reused per chunk.
static const uint32_t kUploadChunk = 1u << 18;   // verts per chunk (3 MB of float3)

static void alloc_buffer(gpu::Device& dev, gpu::Buffer& b, uint64_t size, gpu::Usage usage) {
    if (b.handle && b.size == size) return;
    gpu::release_buffer(b);
    b = gpu::create_buffer(dev, nullptr, size, usage);
}

// SoA x/y/z -> AoS float3 buffer.
static void upload_soa3(gpu::Device& dev, gpu::Buffer& b, const std::vector<float>& x,
                        const std::vector<float>& y, const std::vector<float>& z,
                        uint32_t vc, gpu::Usage usage) {
    alloc_buffer(dev, b, (uint64_t)vc * 3 * sizeof(float), usage);
    std::vector<float> tmp((size_t)std::min(vc, kUploadChunk) * 3);
    for (uint32_t s = 0; s < vc; s += kUploadChunk) {
        const uint32_t n = std::min(kUploadChunk, vc - s);
        for (uint32_t i = 0; i < n; i++) {
            tmp[i*3+0] = x[s+i]; tmp[i*3+1] = y[s+i]; tmp[i*3+2] = z[s+i];
        }
        gpu::write_buffer(dev, b, (uint64_t)s * 3 * sizeof(float), tmp.data(),
                          (uint64_t)n * 3 * sizeof(float));
    }
}

// Per-vertex mask, 0 past the end of mesh.mask (an unmasked mesh has none).
static void upload_mask(gpu::Device& dev, gpu::Buffer& b, const std::vector<float>& mask,
                        uint32_t vc, gpu::Usage usage) {
    alloc_buffer(dev, b, (uint64_t)vc * sizeof(float), usage);
    std::vector<float> tmp(std::min(vc, kUploadChunk));
    for (uint32_t s = 0; s < vc; s += kUploadChunk) {
        const uint32_t n = std::min(kUploadChunk, vc - s);
        for (uint32_t i = 0; i < n; i++) tmp[i] = (s + i < mask.size()) ? mask[s + i] : 0.0f;
        gpu::write_buffer(dev, b, (uint64_t)s * sizeof(float), tmp.data(), (uint64_t)n * sizeof(float));
    }
}

// Paint: Mesh::color is the ACTIVE layer (ssbo_paint_layer); vbo_color shows the
// composite of every layer. A never-painted mesh with no layers reads as white, which
// is also what the composite gives — so the pre-layer world uploads exactly as before.
static inline uint32_t paint_layer_px(const Mesh& mesh, uint32_t v) {
    if (v < mesh.color.size()) return mesh.color[v];
    return mesh.paint_layers.empty() ? 0xFFFFFFFFu : 0u;
}

// ---- Shader sources ----

static const char* bg_vert_src = R"(
#version 330 core
layout(location=0) in vec2 aPos;
out vec2 vUV;
void main() {
    vUV = aPos * 0.5 + 0.5;
    gl_Position = vec4(aPos, 0.999, 1.0);
}
)";

static const char* bg_frag_src = R"(
#version 330 core
in vec2 vUV;
out vec4 fragColor;
void main() {
    // Dark gray gradient: darker at bottom, slightly lighter at top
    float t = vUV.y;
    vec3 bot = vec3(0.18, 0.18, 0.20);
    vec3 top = vec3(0.28, 0.28, 0.30);
    fragColor = vec4(mix(bot, top, t), 1.0);
}
)";

// Matcap Params UBO (std140 at binding 63 — the same convention the compute
// kernels adopted). Declared identically in both stages so the std140 offsets
// agree; each stage uses only the members it needs. Mirrors MatcapParamsGPU.
static const char* matcap_vert_src = R"(
#version 430 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNorm;
layout(location=2) in float aMask;
layout(location=4) in vec4 aColor;   // RGBA8 normalized -> [0,1]; white = unpainted

layout(std140, binding=63) uniform Params {
    mat4 uView;
    mat4 uProj;
    float uFacingThreshold;
    float uObjMask;
    float uPaintVisible;
    float uMatcapContrast;
    float uFlatShading;
    float uObjTintR; float uObjTintG; float uObjTintB;
};

out vec3 vNormView;
out vec3 vPosView;
out float vMask;
out vec4 vColor;

void main() {
    mat3 normalMat = mat3(uView);
    vNormView = normalize(normalMat * aNorm);
    vMask = aMask;
    vColor = vec4(aColor.rgb, uObjMask);   // alpha: the unselected tint (per copy in the instanced twin)
    vec4 posView = uView * vec4(aPos, 1.0);
    // Carried for the flat-shading branch only: the fragment stage differentiates it
    // across the quad to recover the true face plane. Interpolating the position is
    // the only way to get a *geometric* normal here — the mesh is indexed and its
    // vertex normals are averaged, so `flat` on vNormView would just pick one
    // neighbour's average, not the facet.
    vPosView = posView.xyz;
    gl_Position = uProj * posView;
}
)";

static const char* matcap_frag_src = R"(
#version 430 core
in vec3 vNormView;
in vec3 vPosView;
in float vMask;
in vec4 vColor;
out vec4 fragColor;

layout(std140, binding=63) uniform Params {
    mat4 uView;
    mat4 uProj;
    float uFacingThreshold;
    float uObjMask;
    float uPaintVisible;
    float uMatcapContrast;
    float uFlatShading;
    float uObjTintR; float uObjTintG; float uObjTintB;
};

void main() {
    vec3 ns = normalize(vNormView);

    // Flat shading: the facet normal straight off the interpolated view-space
    // position. Derivatives must be taken in uniform control flow, so they are
    // computed unconditionally and only the *choice* branches. The cross product's
    // sign follows the framebuffer's y direction (GL up, WebGPU down) and the
    // triangle winding, so it is flipped into the smooth normal's hemisphere
    // rather than assumed — same line works on both backends.
    vec3 gface = cross(dFdx(vPosView), dFdy(vPosView));
    float glen = length(gface);
    vec3 n = ns;
    if (uFlatShading > 0.5 && glen > 1e-20) {
        gface /= glen;
        n = (dot(gface, ns) < 0.0) ? -gface : gface;
    }
    float rim = 1.0 - abs(n.z);
    float rim2 = rim * rim;

    // Flat ramp (uMatcapContrast = 0): the original look. Keys off n.y alone, so
    // it is flat in z — a bulge and a plane facing the same way shade alike.
    float top = n.y * 0.5 + 0.5;
    float val_flat = (0.35 + 0.45 * top + 0.15 * (1.0 - rim2)) * (1.0 - rim2 * 0.3);

    // Keyed ramp (uMatcapContrast = 1). Key light up-left and tilted toward the
    // viewer — the z term is what makes curvature read.
    vec3 L = normalize(vec3(-0.30, 0.62, 0.72));
    // Wrapped diffuse (soft terminator), squared. The square is the contrast:
    // it pulls the mid-greys apart without crushing the lit side.
    float key = mix(0.35, 1.0, max(dot(n, L), 0.0));
    key *= key;
    float fill = n.y * 0.5 + 0.5;                  // sky/ground ambient
    // Silhouette falloff, deeper than the flat ramp's — this is what gives the
    // form a dark edge to sit against instead of fading into uniform grey.
    // Peak diffuse stops at 0.85, not ~1: the sheen below is additive, so the lit
    // side needs headroom or a smooth sphere clips to a white plastic blob.
    float val_key = (0.05 + 0.66 * key + 0.14 * fill) * (1.0 - rim2 * 0.45);

    float val = mix(val_flat, val_key, uMatcapContrast);

    // Sculpt mask: unmasked (0) = normal, masked (1) = dark
    float shade = mix(1.0, 0.4, vMask);
    val *= shade;

    // Narrow sheen, added untinted: paint gets a clay highlight rather than just
    // a brighter version of its own hue. Fades out with the dial — the flat ramp
    // had none, so at 0 the old look must come back exactly.
    vec3 H = normalize(L + vec3(0.0, 0.0, 1.0));
    float spec = pow(max(dot(n, H), 0.0), 90.0) * 0.16 * shade * uMatcapContrast;

    // Lit albedo: white (default) == matcap grey exactly; paint tints it.
    // uPaintVisible folds the albedo out to white when paint is hidden.
    vec3 col = vec3(val) * mix(vec3(1.0), vColor.rgb, uPaintVisible) + vec3(spec);

    // Object selection mask: deselected objects get a muted tint (user-set colour)
    // vColor.a: 0..1 that, +2 a Cut mesh (red), +4 a ghost. The last two are blended.
    float ghost = vColor.a > 3.5 ? 4.0 : vColor.a > 1.5 ? 2.0 : 0.0;
    float dim = vColor.a - ghost;
    if (ghost == 2.0) col = vec3(0.30 + 0.70 * val, 0.10 + 0.16 * val, 0.09 + 0.14 * val) * (dim > 0.01 ? 0.78 : 1.0);
    else if (dim > 0.01) {
        vec3 tint = vec3(uObjTintR, uObjTintG, uObjTintB);
        col = mix(col, col * tint, dim);
    }
    float alpha = ghost == 0.0 ? 1.0 : ghost == 2.0 ? 0.62 : 0.55;

    float facing = max(n.z, 0.0);
    float edge = abs(facing - uFacingThreshold);
    float px_width = fwidth(facing);
    if (uFacingThreshold > 0.001 && edge < px_width * 0.5) {
        fragColor = vec4(1.0, 1.0, 1.0, 1.0);
    } else {
        fragColor = vec4(col, alpha);
    }
}
)";

// The matcap vertex stage for copies (part_source.h): the same mesh once per CopyGpu, whose 3 rows take it to the world.
// The normal goes by the cofactors, so an uneven scale or a mirror keeps it square to the surface. Same fragment stage.
static const char* matcap_inst_vert_src = R"(
#version 430 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNorm;
layout(location=2) in float aMask;
layout(location=3) in vec2 aCopy;    // id, unselected tint
layout(location=4) in vec4 aColor;
layout(location=5) in vec4 aRow0;
layout(location=6) in vec4 aRow1;
layout(location=7) in vec4 aRow2;

layout(std140, binding=63) uniform Params {
    mat4 uView;
    mat4 uProj;
    float uFacingThreshold;
    float uObjMask;
    float uPaintVisible;
    float uMatcapContrast;
    float uFlatShading;
    float uObjTintR; float uObjTintG; float uObjTintB;
};

out vec3 vNormView;
out vec3 vPosView;
out float vMask;
out vec4 vColor;

void main() {
    vec3 c0 = cross(aRow1.xyz, aRow2.xyz);
    vec3 c1 = cross(aRow2.xyz, aRow0.xyz);
    vec3 c2 = cross(aRow0.xyz, aRow1.xyz);
    float side = dot(aRow0.xyz, c0) < 0.0 ? -1.0 : 1.0;
    vec3 nw = vec3(dot(c0, aNorm), dot(c1, aNorm), dot(c2, aNorm)) * side;
    vec4 p = vec4(aPos, 1.0);
    vNormView = normalize(mat3(uView) * nw);
    vMask = aMask;
    vColor = vec4(aColor.rgb, aCopy.y);
    vec4 posView = uView * vec4(dot(aRow0, p), dot(aRow1, p), dot(aRow2, p), 1.0);
    vPosView = posView.xyz;
    gl_Position = uProj * posView;
}
)";

// Entity-id pick shader: writes linear depth (attachment 0) and a per-draw
// entity id (attachment 2, the R32UI buffer otherwise used for triangle ids).
// Reads only position (location 0), so it runs on both the working VAO and the
// inactive display VAOs (which share the pos/norm/mask/mesh_id attribute layout).
// std140 Params block (binding 63) — byte-identical to PickParamsGPU.
#define PICK_PARAMS_BLOCK \
    "layout(std140, binding=63) uniform Params {\n" \
    "    mat4 uView;\n" \
    "    mat4 uProj;\n" \
    "    uint uEntityId;\n" \
    "};\n"

static const char* pick_vert_src =
"#version 430 core\n"
"layout(location=0) in vec3 aPos;\n"
PICK_PARAMS_BLOCK
R"(
out float vDepth;
void main() {
    vec4 viewPos = uView * vec4(aPos, 1.0);
    vDepth = -viewPos.z;  // linear depth, positive into screen
    gl_Position = uProj * viewPos;
}
)";

static const char* pick_frag_src =
"#version 430 core\n"
PICK_PARAMS_BLOCK
R"(
in float vDepth;
layout(location=0) out float outDepth;
layout(location=2) out uint  outId;
void main() {
    outDepth = vDepth;
    outId = uEntityId;
}
)";

// The pick pass for copies: the id comes with each one.
static const char* pick_inst_vert_src =
"#version 430 core\n"
"layout(location=0) in vec3 aPos;\n"
"layout(location=3) in vec2 aCopy;\n"
"layout(location=5) in vec4 aRow0;\n"
"layout(location=6) in vec4 aRow1;\n"
"layout(location=7) in vec4 aRow2;\n"
PICK_PARAMS_BLOCK
R"(
out float vDepth;
flat out uint vId;
void main() {
    vec4 p = vec4(aPos, 1.0);
    vec4 viewPos = uView * vec4(dot(aRow0, p), dot(aRow1, p), dot(aRow2, p), 1.0);
    vDepth = -viewPos.z;
    vId = uint(aCopy.x + 0.5);
    gl_Position = uProj * viewPos;
}
)";

static const char* pick_inst_frag_src = R"(
#version 430 core
in float vDepth;
flat in uint vId;
layout(location=0) out float outDepth;
layout(location=2) out uint  outId;
void main() {
    outDepth = vDepth;
    outId = vId;
}
)";

// std140 Params block (binding 63) — byte-identical to CursorParamsGPU. Declared
// in both stages so the offsets agree; each stage uses only the members it needs.
#define CURSOR_PARAMS_BLOCK \
    "layout(std140, binding=63) uniform Params {\n" \
    "    vec2 uCenter;\n" \
    "    vec2 uScreenSize;\n" \
    "    vec3 uNormal;   float uRadius;\n" \
    "    vec3 uCamRight; float uBaseThick;\n" \
    "    vec3 uCamUp;    float uFrontBoost;\n" \
    "    vec3 uCamFwd;\n" \
    "    vec4 uColor;\n" \
    "};\n"

static const char* cursor_vert_src =
"#version 430 core\n"
"layout(location=0) in vec2 aLocal;\n"   // unit circle (cos, sin)
"layout(location=1) in float aOuter;\n"  // 0 = inner rim vertex, 1 = outer
CURSOR_PARAMS_BLOCK
R"(
out float vFront;

void main() {
    vec3 N = normalize(uNormal);

    // Single tangent-plane basis (U, V) ⊥ N. Used for BOTH the world-space
    // rim (shading) and the screen-space ellipse (shape), so rim_world and
    // ellipse_rim always describe the same point on the disc.
    vec3 ref = (abs(dot(uCamRight, N)) < 0.95) ? uCamRight : uCamUp;
    vec3 U = normalize(ref - dot(ref, N) * N);
    vec3 V = cross(N, U);

    // Project the tangent basis into screen pixel space. Screen Y grows down,
    // so flip the up component.
    vec2 u_screen = vec2(dot(U, uCamRight), -dot(U, uCamUp));
    vec2 v_screen = vec2(dot(V, uCamRight), -dot(V, uCamUp));

    // Visibility clamp: at grazing angles one of the projected basis vectors
    // collapses toward zero, making the ring vanish. Lift the shorter one to
    // a minimum length, perpendicular to the longer one, so the ring keeps a
    // visible sliver at the silhouette without distorting face-on geometry.
    const float MIN_VIS = 0.18;
    float u_len = length(u_screen);
    float v_len = length(v_screen);
    if (u_len < MIN_VIS) {
        if (u_len > 1e-5) {
            u_screen *= (MIN_VIS / u_len);
        } else {
            vec2 vn = normalize(v_screen);
            u_screen = MIN_VIS * vec2(-vn.y, vn.x);
        }
    }
    if (v_len < MIN_VIS) {
        if (v_len > 1e-5) {
            v_screen *= (MIN_VIS / v_len);
        } else {
            vec2 un = normalize(u_screen);
            v_screen = MIN_VIS * vec2(-un.y, un.x);
        }
    }

    // Rim point on the projected ellipse (unit-radius before uRadius scale).
    vec2 ellipse_rim = u_screen * aLocal.x + v_screen * aLocal.y;

    // Outward direction = perpendicular to the parametric tangent,
    // flipped to point away from the ring center.
    vec2 dpos_dt = -u_screen * aLocal.y + v_screen * aLocal.x;
    vec2 outward = vec2(-dpos_dt.y, dpos_dt.x);
    if (dot(outward, ellipse_rim) < 0.0) outward = -outward;
    float out_len = length(outward);
    outward = (out_len > 1e-6) ? (outward / out_len) : vec2(1.0, 0.0);

    // Front/back shading: positive when the rim point sits closer to the
    // camera than the surface center. Same (U, V) parameterization as the
    // screen position, so shading aligns with the visible rim point.
    vec3 rim_world = U * aLocal.x + V * aLocal.y;
    vFront = -dot(rim_world, uCamFwd);

    // Thickness grows on front half, shrinks on back
    float tFront = clamp(vFront, 0.0, 1.0);
    float halfThick = (uBaseThick + uFrontBoost * tFront) * 0.5;

    vec2 screen = uCenter
                + ellipse_rim * uRadius
                + outward * (aOuter - 0.5) * 2.0 * halfThick;

    vec2 ndc = (screen / uScreenSize) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

static const char* cursor_frag_src =
"#version 430 core\n"
CURSOR_PARAMS_BLOCK
R"(
in float vFront;
out vec4 fragColor;
void main() {
    // vFront roughly in [-1, 1]. Darken back, keep front near full.
    float t = clamp(vFront * 0.5 + 0.5, 0.0, 1.0);
    float bright = mix(0.78, 1.12, t);
    float a = uColor.a * mix(0.82, 1.0, t);
    fragColor = vec4(uColor.rgb * bright, a);
}
)";

// ---- Crosshair (center X marker) ----
// std140 Params block (binding 63) — byte-identical to CrosshairParamsGPU.
#define CROSSHAIR_PARAMS_BLOCK \
    "layout(std140, binding=63) uniform Params {\n" \
    "    vec2 uCenter;\n" \
    "    vec2 uScreenSize;\n" \
    "    vec4 uColor;\n" \
    "};\n"

static const char* crosshair_vert_src =
"#version 430 core\n"
"layout(location=0) in vec2 aPos;\n"
CROSSHAIR_PARAMS_BLOCK
R"(
void main() {
    vec2 screen = uCenter + aPos;
    vec2 ndc = (screen / uScreenSize) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

static const char* crosshair_frag_src =
"#version 430 core\n"
CROSSHAIR_PARAMS_BLOCK
R"(
out vec4 fragColor;
void main() { fragColor = uColor; }
)";

// ---- Brush shadow (screen-space filled disc = actual sculpt footprint) ----
// std140 Params block (binding 63) — byte-identical to ShadowParamsGPU.
#define SHADOW_PARAMS_BLOCK \
    "layout(std140, binding=63) uniform Params {\n" \
    "    vec2 uCenter;\n" \
    "    float uRadius;\n" \
    "    vec2 uScreenSize;\n" \
    "    vec4 uColor;\n" \
    "};\n"

static const char* cursor_shadow_vert_src =
"#version 430 core\n"
"layout(location=0) in vec2 aPos;\n"   // unit-disc triangle-list vertex (centre or rim)
SHADOW_PARAMS_BLOCK
R"(
out float vDist;
void main() {
    vDist = length(aPos);  // 0 = center, 1 = rim
    vec2 screen = uCenter + aPos * uRadius;
    vec2 ndc = (screen / uScreenSize) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

static const char* cursor_shadow_frag_src =
"#version 430 core\n"
SHADOW_PARAMS_BLOCK
R"(
in float vDist;
out vec4 fragColor;
void main() {
    // Soft falloff near the rim; slight dip in the center so the disc reads
    // as a halo rather than a solid puck.
    float edge = 1.0 - smoothstep(0.72, 1.0, vDist);
    float core = 0.55 + 0.45 * smoothstep(0.0, 0.55, vDist);
    float a = uColor.a * edge * core;
    fragColor = vec4(uColor.rgb, a);
}
)";

// ---- Screen buffer MRT shaders (for brush pipeline) ----

// std140 Params block (binding 63) — byte-identical to ScreenParamsGPU.
#define SCREEN_PARAMS_BLOCK \
    "layout(std140, binding=63) uniform Params {\n" \
    "    mat4 uView;\n" \
    "    mat4 uProj;\n" \
    "};\n"

// No vertex buffers: each corner is read by index straight from the working mesh
// (index list, positions, normals), like the textured pipeline. The triangle id and
// barycentrics the pass writes are per corner, which shared indexed vertices cannot
// carry; this used to be solved with a flat, de-indexed copy of the whole mesh
// (36 B/tri pos + norm, 12 B/tri id + bary: 6.8 GB at 62.9M tris, and over WebGPU's
// 2 GiB buffer limit). The corner number gives both for free.
static const char* screen_buf_vert_src =
"#version 430 core\n"
"layout(std430, binding=10) readonly buffer SIdx { uint  s_idx[]; };\n"
"layout(std430, binding=11) readonly buffer SPos { float s_pos[]; };\n"
"layout(std430, binding=12) readonly buffer SNrm { float s_nrm[]; };\n"
SCREEN_PARAMS_BLOCK
R"(
out vec3 vNormWorld;
out float vDepth;
flat out uint vTriID;
out vec2 vBary;

void main() {
    uint cid = uint(gl_VertexID);
    uint v = s_idx[cid];
    vec3 aPos = vec3(s_pos[3u * v], s_pos[3u * v + 1u], s_pos[3u * v + 2u]);
    vec3 aNorm = vec3(s_nrm[3u * v], s_nrm[3u * v + 1u], s_nrm[3u * v + 2u]);
    vec4 viewPos = uView * vec4(aPos, 1.0);
    // World-space normal written to the normal attachment — brush back-projection
    // (apply_draw in brush.cpp) treats this as a world-space direction to displace
    // vertices along. Do NOT transform by uView here: view-space normals would
    // make every visible surface read as ~(0,0,1), producing direction-locked
    // "cannon" extrusions along world +z regardless of camera angle.
    // A zero normal (a crushed fan: guard_normal returns 0 there) must not be
    // normalized: that is NaN, and a NaN texel in this buffer poisons the brushes that
    // average it (see Renderer::sample_depth). Zero reads as background instead.
    float nl2 = dot(aNorm, aNorm);
    vNormWorld = nl2 > 1e-20 ? aNorm * inversesqrt(nl2) : vec3(0.0);
    vDepth = -viewPos.z;  // linear depth (positive into screen)
    vTriID = cid / 3u;
    // Corner 0 = (1,0), 1 = (0,1), 2 = (0,0).
    uint corner = cid % 3u;
    vBary = vec2(corner == 0u ? 1.0 : 0.0, corner == 1u ? 1.0 : 0.0);
    gl_Position = uProj * viewPos;
}
)";

static const char* screen_buf_frag_src = R"(
#version 430 core
in vec3 vNormWorld;
in float vDepth;
flat in uint vTriID;
in vec2 vBary;

layout(location=0) out float outDepth;
layout(location=1) out vec4 outNormal;
layout(location=2) out uint outTriID;
layout(location=3) out vec2 outBary;

void main() {
    outDepth = vDepth;
    // Same guard per pixel: across a fold the corners' normals point opposite ways and
    // the interpolated one can pass through zero.
    float nl2 = dot(vNormWorld, vNormWorld);
    outNormal = vec4(nl2 > 1e-12 ? vNormWorld * inversesqrt(nl2) : vec3(0.0), 1.0);
    outTriID = vTriID;
    outBary = vBary;
}
)";

// Wireframe overlay, screen-space fat lines. GL wide lines are capped/deprecated
// in core profile and WebGPU has no line width at all, so each edge is drawn as
// a camera-facing quad (2 tris = 6 verts) expanded in the VERTEX shader: no
// vertex buffer — gl_VertexID pulls the edge's endpoints from the mesh position
// SSBO via an edge-pair SSBO. The lateral coordinate (±1 across the ribbon)
// feathers alpha over the outermost ~1px in the fragment stage → antialiased on
// every backend, any width. Depth bias moved into the shader (toward-viewer NDC
// nudge) since polygon offset can't apply to what is now fill geometry.
// std140 Params block (binding 63) — byte-identical to DebugParamsGPU.
#define DEBUG_PARAMS_BLOCK \
    "layout(std140, binding=63) uniform Params {\n" \
    "    mat4 uView;\n" \
    "    mat4 uProj;\n" \
    "    vec2 uViewport;\n" \
    "    float uHalfW;\n" \
    "    float uBias;\n" \
    "};\n"

static const char* debug_vert_src =
"#version 430 core\n"
"layout(std430, binding = 0) readonly buffer PosIn { float vpos[]; };\n"
"layout(std430, binding = 1) readonly buffer EdgeIn { uint eidx[]; };\n"
DEBUG_PARAMS_BLOCK
R"(
out float vLat;
void main() {
    uint vid = uint(gl_VertexID);
    uint e = vid / 6u;
    uint c = vid % 6u;
    uint ia = eidx[e*2u+0u], ib = eidx[e*2u+1u];
    vec4 ca = uProj * uView * vec4(vpos[ia*3u+0u], vpos[ia*3u+1u], vpos[ia*3u+2u], 1.0);
    vec4 cb = uProj * uView * vec4(vpos[ib*3u+0u], vpos[ib*3u+1u], vpos[ib*3u+2u], 1.0);
    vec2 sa = (ca.xy / ca.w * 0.5 + 0.5) * uViewport;
    vec2 sb = (cb.xy / cb.w * 0.5 + 0.5) * uViewport;
    vec2 d  = sb - sa;
    vec2 n  = vec2(-d.y, d.x) / max(length(d), 1e-4);
    // 6 verts -> 2 tris over ribbon corners 0:A+ 1:A- 2:B+ 3:B-
    uint corner = (c == 0u) ? 0u : (c == 1u || c == 4u) ? 1u : (c == 5u) ? 3u : 2u;
    bool  atB  = corner >= 2u;
    float side = (corner == 1u || corner == 3u) ? -1.0 : 1.0;
    vec4 clip = atB ? cb : ca;
    vec2 sp   = (atB ? sb : sa) + n * (side * uHalfW);
    vec2 ndc  = sp / uViewport * 2.0 - 1.0;
    gl_Position = vec4(ndc * clip.w, clip.z - uBias * clip.w, clip.w);
    vLat = side;
}
)";

static const char* debug_edge_frag_src =
"#version 430 core\n"
DEBUG_PARAMS_BLOCK
R"(
in float vLat;
out vec4 fragColor;
void main() {
    float aa = clamp((1.0 - abs(vLat)) * uHalfW, 0.0, 1.0);   // ~1px edge feather
    fragColor = vec4(0.08, 0.33, 0.42, aa);   // Aegean blue, cypress-green tinge
}
)";

// Overlay wire: the debug ribbon, but each segment pulled from a per-frame buffer of
// 10 floats (a xyz, b xyz, rgba bits, width px, pull, spare). The pull moves only the
// depth: the point is drawn where it is and depth-tested as if `pull` world units
// nearer the eye. In perspective never past a tenth of its own depth, so it can't cross
// the eye; ortho has no eye to cross, and zoomed in, the sculpt reaches past z = 0, where
// that limit held the point back behind the sculpt.
static const char* ov_line_vert_src =
"#version 430 core\n"
"layout(std430, binding = 0) readonly buffer SegIn { float seg[]; };\n"
DEBUG_PARAMS_BLOCK
R"(
out vec4 vCol;
out float vLat;
out float vHw;
float lifted(float z, float pull) { return uProj[3][3] > 0.5 ? z + pull : min(z + pull, z * 0.1); }
void main() {
    uint vid = uint(gl_VertexID);
    uint e = vid / 6u;
    uint c = vid % 6u;
    uint s = e * 10u;
    vec4 va = uView * vec4(seg[s], seg[s+1u], seg[s+2u], 1.0);
    vec4 vb = uView * vec4(seg[s+3u], seg[s+4u], seg[s+5u], 1.0);
    float pull = seg[s+8u];
    float hw = seg[s+7u] * 0.5 + 0.5;
    vec4 ca = uProj * va, cb = uProj * vb;
    vec4 pa = uProj * vec4(va.xy, lifted(va.z, pull), 1.0);
    vec4 pb = uProj * vec4(vb.xy, lifted(vb.z, pull), 1.0);
    vec2 sa = (ca.xy / ca.w * 0.5 + 0.5) * uViewport;
    vec2 sb = (cb.xy / cb.w * 0.5 + 0.5) * uViewport;
    vec2 d  = sb - sa;
    vec2 n  = vec2(-d.y, d.x) / max(length(d), 1e-4);
    uint corner = (c == 0u) ? 0u : (c == 1u || c == 4u) ? 1u : (c == 5u) ? 3u : 2u;
    bool  atB  = corner >= 2u;
    float side = (corner == 1u || corner == 3u) ? -1.0 : 1.0;
    vec4 clip = atB ? cb : ca;
    vec4 pc   = atB ? pb : pa;
    vec2 sp   = (atB ? sb : sa) + n * (side * hw);
    vec2 ndc  = sp / uViewport * 2.0 - 1.0;
    gl_Position = vec4(ndc * clip.w, max(pc.z / pc.w, -0.9999) * clip.w, clip.w);
    vCol = unpackUnorm4x8(floatBitsToUint(seg[s+6u]));
    vLat = side;
    vHw = hw;
}
)";

static const char* ov_line_frag_src =
"#version 430 core\n"
R"(
in vec4 vCol;
in float vLat;
in float vHw;
out vec4 fragColor;
void main() {
    float aa = clamp((1.0 - abs(vLat)) * vHw, 0.0, 1.0);   // ~1px edge feather
    fragColor = vec4(vCol.rgb, vCol.a * aa);
}
)";

// Overlay fills: plain triangles, 5 floats a corner (xyz, rgba bits, pull), the pull
// as for the lines.
static const char* ov_tri_vert_src =
"#version 430 core\n"
"layout(std430, binding = 0) readonly buffer TriIn { float tv[]; };\n"
DEBUG_PARAMS_BLOCK
R"(
out vec4 vCol;
float lifted(float z, float pull) { return uProj[3][3] > 0.5 ? z + pull : min(z + pull, z * 0.1); }
void main() {
    uint s = uint(gl_VertexID) * 5u;
    vec4 v = uView * vec4(tv[s], tv[s+1u], tv[s+2u], 1.0);
    vec4 c = uProj * v;
    vec4 p = uProj * vec4(v.xy, lifted(v.z, tv[s+4u]), 1.0);
    gl_Position = vec4(c.xy, max(p.z / p.w, -0.9999) * c.w, c.w);
    vCol = unpackUnorm4x8(floatBitsToUint(tv[s+3u]));
}
)";

static const char* ov_tri_frag_src =
"#version 430 core\n"
R"(
in vec4 vCol;
out vec4 fragColor;
void main() { fragColor = vCol; }
)";

// ---- WGSL render shaders (WebGPU backend) ----
// One module per program, vs_main + fs_main (the names the seam hardcodes). The
// std140 Params blocks mirror the *ParamsGPU structs above byte-for-byte — WGSL's
// uniform layout matches std140 for these flat scalar/vec/mat members. No clip-Z
// remap in the shaders: get_projection_matrix already bakes the GL[-1,1] → WebGPU[0,1]
// z remap into the matrix on this backend, for both projections (see camera.cpp).

static const char* bg_wgsl_src = R"WGSL(
struct VSOut { @builtin(position) pos: vec4<f32>, @location(0) uv: vec2<f32> };
@vertex
fn vs_main(@location(0) aPos: vec2<f32>) -> VSOut {
    var o: VSOut;
    o.uv = aPos * 0.5 + 0.5;
    o.pos = vec4<f32>(aPos, 0.999, 1.0);
    return o;
}
@fragment
fn fs_main(in: VSOut) -> @location(0) vec4<f32> {
    let t = in.uv.y;
    let bot = vec3<f32>(0.18, 0.18, 0.20);
    let top = vec3<f32>(0.28, 0.28, 0.30);
    return vec4<f32>(mix(bot, top, t), 1.0);
}
)WGSL";

// In three pieces: the instanced twin (copies, part_source.h) swaps the vertex stage and shares the rest.
static const char* matcap_wgsl_head = R"WGSL(
struct Params {
    view: mat4x4<f32>,
    proj: mat4x4<f32>,
    facing_threshold: f32,
    obj_mask: f32,
    paint_visible: f32,
    matcap_contrast: f32,
    flat_shading: f32,
    obj_tint_r: f32,
    obj_tint_g: f32,
    obj_tint_b: f32,
};
@group(0) @binding(63) var<uniform> P: Params;
struct VSOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) nrm: vec3<f32>,
    @location(1) mask: f32,
    @location(2) color: vec4<f32>,
    @location(3) posView: vec3<f32>,
};
)WGSL";
static const char* matcap_wgsl_vert = R"WGSL(@vertex
fn vs_main(@location(0) aPos: vec3<f32>, @location(1) aNorm: vec3<f32>,
           @location(2) aMask: f32, @location(4) aColor: vec4<f32>) -> VSOut {
    var o: VSOut;
    let nm = mat3x3<f32>(P.view[0].xyz, P.view[1].xyz, P.view[2].xyz);
    o.nrm = normalize(nm * aNorm);
    o.mask = aMask;
    o.color = vec4<f32>(aColor.rgb, P.obj_mask);   // alpha: the unselected tint
    let posView = P.view * vec4<f32>(aPos, 1.0);
    o.posView = posView.xyz;
    o.pos = P.proj * posView;
    return o;
}
)WGSL";
static const char* matcap_wgsl_inst_vert = R"WGSL(@vertex
fn vs_main(@location(0) aPos: vec3<f32>, @location(1) aNorm: vec3<f32>,
           @location(2) aMask: f32, @location(3) aCopy: vec2<f32>, @location(4) aColor: vec4<f32>,
           @location(5) aRow0: vec4<f32>, @location(6) aRow1: vec4<f32>, @location(7) aRow2: vec4<f32>) -> VSOut {
    var o: VSOut;
    let c0 = cross(aRow1.xyz, aRow2.xyz);
    let c1 = cross(aRow2.xyz, aRow0.xyz);
    let c2 = cross(aRow0.xyz, aRow1.xyz);
    let mirrored = 0.0 > dot(aRow0.xyz, c0);
    let side = select(1.0, -1.0, mirrored);
    let nw = vec3<f32>(dot(c0, aNorm), dot(c1, aNorm), dot(c2, aNorm)) * side;
    let p = vec4<f32>(aPos, 1.0);
    let nm = mat3x3<f32>(P.view[0].xyz, P.view[1].xyz, P.view[2].xyz);
    o.nrm = normalize(nm * nw);
    o.mask = aMask;
    o.color = vec4<f32>(aColor.rgb, aCopy.y);
    let posView = P.view * vec4<f32>(dot(aRow0, p), dot(aRow1, p), dot(aRow2, p), 1.0);
    o.posView = posView.xyz;
    o.pos = P.proj * posView;
    return o;
}
)WGSL";
static const char* matcap_wgsl_frag = R"WGSL(@fragment
fn fs_main(in: VSOut) -> @location(0) vec4<f32> {
    let ns = normalize(in.nrm);
    // Flat shading — see the GLSL twin for why the facet normal comes from the
    // position derivatives and why its sign is resolved against ns.
    var gface = cross(dpdx(in.posView), dpdy(in.posView));
    let glen = length(gface);
    var n = ns;
    let want_flat = P.flat_shading > 0.5;
    let usable = glen > 1e-20;
    if (want_flat && usable) {
        gface = gface / glen;
        // Comparison kept on its own let line, and written as `>` — Tint reads a
        // bare `<` in an expression as the start of a template list.
        let facing_viewer = dot(gface, ns) > 0.0;
        if (!facing_viewer) { gface = -gface; }
        n = gface;
    }
    let rim = 1.0 - abs(n.z);
    let rim2 = rim * rim;
    let top = n.y * 0.5 + 0.5;
    let val_flat = (0.35 + 0.45 * top + 0.15 * (1.0 - rim2)) * (1.0 - rim2 * 0.3);
    let L = normalize(vec3<f32>(-0.30, 0.62, 0.72));
    var key = mix(0.35, 1.0, max(dot(n, L), 0.0));
    key = key * key;
    let fill = n.y * 0.5 + 0.5;
    let val_key = (0.05 + 0.66 * key + 0.14 * fill) * (1.0 - rim2 * 0.45);
    var val = mix(val_flat, val_key, P.matcap_contrast);
    let shade = mix(1.0, 0.4, in.mask);
    val = val * shade;
    let H = normalize(L + vec3<f32>(0.0, 0.0, 1.0));
    let spec = pow(max(dot(n, H), 0.0), 90.0) * 0.16 * shade * P.matcap_contrast;
    var col = vec3<f32>(val) * mix(vec3<f32>(1.0), in.color.rgb, P.paint_visible) + vec3<f32>(spec);
    // in.color.a: see the GLSL twin.
    let is_cut = in.color.a > 1.5;
    let is_ghost = in.color.a > 3.5;
    var base = 0.0;
    var alpha = 1.0;
    if (is_cut) { base = 2.0; alpha = 0.62; }
    if (is_ghost) { base = 4.0; alpha = 0.55; }
    let dim = in.color.a - base;
    let dimmed = dim > 0.01;
    if (is_cut && !is_ghost) {
        col = vec3<f32>(0.30 + 0.70 * val, 0.10 + 0.16 * val, 0.09 + 0.14 * val) * select(1.0, 0.78, dimmed);
    } else if (dimmed) {
        let tint = vec3<f32>(P.obj_tint_r, P.obj_tint_g, P.obj_tint_b);
        col = mix(col, col * tint, dim);
    }
    let facing = max(n.z, 0.0);
    let edge = abs(facing - P.facing_threshold);
    let px_width = fwidth(facing);
    if (P.facing_threshold > 0.001 && edge < px_width * 0.5) {
        return vec4<f32>(1.0, 1.0, 1.0, 1.0);
    }
    return vec4<f32>(col, alpha);
}
)WGSL";

// ---- Textured sculpt (an imported glTF wearing its base colour) ----------------------
// The matcap above, with the texture multiplied into the albedo and any normal map
// bent into the normal. Its tangents come from the screen derivatives of position and
// UV, not from a buffer, so they follow the surface as it's sculpted. Its UVs are per CORNER
// (a welded sculpt's seams run through shared vertices), which an indexed draw can't
// feed, so this one is a plain draw of 3 x tris corners that fetches its own vertex:
// index buffer, then pos/norm/mask/colour by that index, all bound as read-only storage.
// The very buffers the brushes write, so a stroke shows with no extra copy. Lighting
// is the matcap's, line for line: change one, change this twin (the facing-threshold
// band is left out: the knob is gone and the branch was inert).
static const char* textured_vert_src = R"(
#version 430 core
layout(std430, binding=10) readonly buffer TIdx  { uint  t_idx[];  };
layout(std430, binding=11) readonly buffer TPos  { float t_pos[];  };
layout(std430, binding=12) readonly buffer TNrm  { float t_nrm[];  };
layout(std430, binding=13) readonly buffer TMask { float t_mask[]; };
layout(std430, binding=14) readonly buffer TCol  { uint  t_col[];  };
layout(std430, binding=15) readonly buffer TUV   { float t_uv[];   };

layout(std140, binding=63) uniform Params {
    mat4 uView;
    mat4 uProj;
    float uFacingThreshold;
    float uObjMask;
    float uPaintVisible;
    float uMatcapContrast;
    float uFlatShading;
    float uObjTintR; float uObjTintG; float uObjTintB;
};

out vec3 vNormView;
out vec3 vPosView;
out float vMask;
out vec4 vColor;
out vec2 vUV;

void main() {
    uint cid = uint(gl_VertexID);
    uint v = t_idx[cid];
    vec3 aPos = vec3(t_pos[3u * v], t_pos[3u * v + 1u], t_pos[3u * v + 2u]);
    vec3 aNorm = vec3(t_nrm[3u * v], t_nrm[3u * v + 1u], t_nrm[3u * v + 2u]);
    mat3 normalMat = mat3(uView);
    vNormView = normalize(normalMat * aNorm);
    vMask = t_mask[v];
    vColor = unpackUnorm4x8(t_col[v]);
    // Mesh UVs have v up (OBJ); the texture's row 0 is the image's top, at t = 0.
    vUV = vec2(t_uv[2u * cid], 1.0 - t_uv[2u * cid + 1u]);
    vec4 posView = uView * vec4(aPos, 1.0);
    vPosView = posView.xyz;
    gl_Position = uProj * posView;
}
)";

static const char* textured_frag_src = R"(
#version 430 core
in vec3 vNormView;
in vec3 vPosView;
in float vMask;
in vec4 vColor;
in vec2 vUV;
out vec4 fragColor;
layout(binding=0) uniform sampler2D uTex;
layout(binding=2) uniform sampler2D uNormalMap;
layout(std140, binding=62) uniform TexParams { vec4 uTexMix; };   // x: the Texture row, y: 1 = has a normal map

layout(std140, binding=63) uniform Params {
    mat4 uView;
    mat4 uProj;
    float uFacingThreshold;
    float uObjMask;
    float uPaintVisible;
    float uMatcapContrast;
    float uFlatShading;
    float uObjTintR; float uObjTintG; float uObjTintB;
};

void main() {
    vec3 ns = normalize(vNormView);
    vec3 gface = cross(dFdx(vPosView), dFdy(vPosView));
    float glen = length(gface);
    vec3 n = ns;
    if (uFlatShading > 0.5 && glen > 1e-20) {
        gface /= glen;
        n = (dot(gface, ns) < 0.0) ? -gface : gface;
    }
    // Normal map, in the frame it was baked in: n = x T + y B + z N, B = sign * cross(N, T).
    // dP/du and dP/dv from how position and UV change per pixel. uv has v up, as the map's
    // green does. Solved out with det, so the screen's y direction doesn't matter.
    vec3 tn = texture(uNormalMap, vUV).rgb * 2.0 - 1.0;
    vec2 uv = vec2(vUV.x, 1.0 - vUV.y);
    vec3 dpx = dFdx(vPosView), dpy = dFdy(vPosView);
    vec2 dux = dFdx(uv), duy = dFdy(uv);
    float det = dux.x * duy.y - duy.x * dux.y;
    vec3 T = (dpx * duy.y - dpy * dux.y) * sign(det);
    vec3 Bu = (dpy * dux.x - dpx * duy.x) * sign(det);
    T -= n * dot(n, T);
    float tlen = length(T);
    if (uTexMix.y > 0.5 && tlen > 1e-20) {
        T /= tlen;
        vec3 B = cross(n, T);
        if (dot(B, Bu) < 0.0) B = -B;
        n = normalize(mix(n, normalize(tn.x * T + tn.y * B + tn.z * n), uTexMix.x));
    }
    float rim = 1.0 - abs(n.z);
    float rim2 = rim * rim;
    float top = n.y * 0.5 + 0.5;
    float val_flat = (0.35 + 0.45 * top + 0.15 * (1.0 - rim2)) * (1.0 - rim2 * 0.3);
    vec3 L = normalize(vec3(-0.30, 0.62, 0.72));
    float key = mix(0.35, 1.0, max(dot(n, L), 0.0));
    key *= key;
    float fill = n.y * 0.5 + 0.5;
    float val_key = (0.05 + 0.66 * key + 0.14 * fill) * (1.0 - rim2 * 0.45);
    float val = mix(val_flat, val_key, uMatcapContrast);
    float shade = mix(1.0, 0.4, vMask);
    val *= shade;
    vec3 H = normalize(L + vec3(0.0, 0.0, 1.0));
    float spec = pow(max(dot(n, H), 0.0), 90.0) * 0.16 * shade * uMatcapContrast;
    // Paint tints the texture, faded toward white by the panel's Texture row; hiding
    // paint shows the bare clay, texture and all.
    vec3 albedo = vColor.rgb * mix(vec3(1.0), texture(uTex, vUV).rgb, uTexMix.x);
    vec3 col = vec3(val) * mix(vec3(1.0), albedo, uPaintVisible) + vec3(spec);
    if (uObjMask > 0.0) {
        vec3 tint = vec3(uObjTintR, uObjTintG, uObjTintB);
        col = mix(col, col * tint, uObjMask);
    }
    fragColor = vec4(col, 1.0);
}
)";

static const char* textured_wgsl_src = R"WGSL(
struct Params {
    view: mat4x4<f32>,
    proj: mat4x4<f32>,
    facing_threshold: f32,
    obj_mask: f32,
    paint_visible: f32,
    matcap_contrast: f32,
    flat_shading: f32,
    obj_tint_r: f32,
    obj_tint_g: f32,
    obj_tint_b: f32,
};
@group(0) @binding(63) var<uniform> P: Params;
struct TexParams { mix_x: vec4<f32>, };
@group(0) @binding(62) var<uniform> TP: TexParams;
@group(0) @binding(0) var tex_color: texture_2d<f32>;
@group(0) @binding(1) var tex_samp: sampler;
@group(0) @binding(2) var normal_tex: texture_2d<f32>;
@group(0) @binding(3) var normal_samp: sampler;
@group(0) @binding(10) var<storage, read> t_idx: array<u32>;
@group(0) @binding(11) var<storage, read> t_pos: array<f32>;
@group(0) @binding(12) var<storage, read> t_nrm: array<f32>;
@group(0) @binding(13) var<storage, read> t_mask: array<f32>;
@group(0) @binding(14) var<storage, read> t_col: array<u32>;
@group(0) @binding(15) var<storage, read> t_uv: array<f32>;
struct VSOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) nrm: vec3<f32>,
    @location(1) mask: f32,
    @location(2) color: vec4<f32>,
    @location(3) posView: vec3<f32>,
    @location(4) uv: vec2<f32>,
};
@vertex
fn vs_main(@builtin(vertex_index) cid: u32) -> VSOut {
    var o: VSOut;
    let v = t_idx[cid];
    let aPos = vec3<f32>(t_pos[3u * v], t_pos[3u * v + 1u], t_pos[3u * v + 2u]);
    let aNorm = vec3<f32>(t_nrm[3u * v], t_nrm[3u * v + 1u], t_nrm[3u * v + 2u]);
    let nm = mat3x3<f32>(P.view[0].xyz, P.view[1].xyz, P.view[2].xyz);
    o.nrm = normalize(nm * aNorm);
    o.mask = t_mask[v];
    o.color = unpack4x8unorm(t_col[v]);
    o.uv = vec2<f32>(t_uv[2u * cid], 1.0 - t_uv[2u * cid + 1u]);
    let posView = P.view * vec4<f32>(aPos, 1.0);
    o.posView = posView.xyz;
    o.pos = P.proj * posView;
    return o;
}
@fragment
fn fs_main(in: VSOut) -> @location(0) vec4<f32> {
    let ns = normalize(in.nrm);
    var gface = cross(dpdx(in.posView), dpdy(in.posView));
    let glen = length(gface);
    var n = ns;
    let want_flat = P.flat_shading > 0.5;
    let usable = glen > 1e-20;
    if (want_flat && usable) {
        gface = gface / glen;
        let facing_viewer = dot(gface, ns) > 0.0;
        if (!facing_viewer) { gface = -gface; }
        n = gface;
    }
    // See the GLSL twin.
    let tn = textureSample(normal_tex, normal_samp, in.uv).rgb * 2.0 - 1.0;
    let uv_up = vec2<f32>(in.uv.x, 1.0 - in.uv.y);
    let dpx = dpdx(in.posView);
    let dpy = dpdy(in.posView);
    let dux = dpdx(uv_up);
    let duy = dpdy(uv_up);
    let det = dux.x * duy.y - duy.x * dux.y;
    var tng = (dpx * duy.y - dpy * dux.y) * sign(det);
    let bu = (dpy * dux.x - dpx * duy.x) * sign(det);
    tng = tng - n * dot(n, tng);
    let tlen = length(tng);
    let has_map = TP.mix_x.y > 0.5;
    let tng_ok = tlen > 1e-20;
    if (has_map && tng_ok) {
        tng = tng / tlen;
        var btn = cross(n, tng);
        let btn_back = dot(btn, bu) < 0.0;
        if (btn_back) { btn = -btn; }
        n = normalize(mix(n, normalize(tn.x * tng + tn.y * btn + tn.z * n), TP.mix_x.x));
    }
    let rim = 1.0 - abs(n.z);
    let rim2 = rim * rim;
    let top = n.y * 0.5 + 0.5;
    let val_flat = (0.35 + 0.45 * top + 0.15 * (1.0 - rim2)) * (1.0 - rim2 * 0.3);
    let L = normalize(vec3<f32>(-0.30, 0.62, 0.72));
    var key = mix(0.35, 1.0, max(dot(n, L), 0.0));
    key = key * key;
    let fill = n.y * 0.5 + 0.5;
    let val_key = (0.05 + 0.66 * key + 0.14 * fill) * (1.0 - rim2 * 0.45);
    var val = mix(val_flat, val_key, P.matcap_contrast);
    let shade = mix(1.0, 0.4, in.mask);
    val = val * shade;
    let H = normalize(L + vec3<f32>(0.0, 0.0, 1.0));
    let spec = pow(max(dot(n, H), 0.0), 90.0) * 0.16 * shade * P.matcap_contrast;
    let albedo = in.color.rgb * mix(vec3<f32>(1.0), textureSample(tex_color, tex_samp, in.uv).rgb, TP.mix_x.x);
    var col = vec3<f32>(val) * mix(vec3<f32>(1.0), albedo, P.paint_visible) + vec3<f32>(spec);
    if (P.obj_mask > 0.0) {
        let tint = vec3<f32>(P.obj_tint_r, P.obj_tint_g, P.obj_tint_b);
        col = mix(col, col * tint, P.obj_mask);
    }
    return vec4<f32>(col, 1.0);
}
)WGSL";

// ---- Bake preview (UV mode) ----------------------------------------------------------
// The retopo mesh as a triangle soup wearing the baked maps: the colour map as albedo,
// the normal map decoded in the MikkTSpace frame it was baked in (n = x T + y B + z N,
// B = sign * cross(N, T), all as interpolated), lit by the sculpt's own matcap formula
// so the two read alike when toggled. Colour map at texture binding 0, normal map at 2.
struct BakedParamsGPU {
    float view[16];
    float proj[16];
    float use_normal;
    float use_color;
    float flip_green;
    float matcap_contrast;
};
static_assert(sizeof(BakedParamsGPU) == 144, "baked Params UBO must be 144 bytes (std140)");

static const char* baked_vert_src = R"(
#version 430 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNorm;
layout(location=2) in vec4 aTan;
layout(location=3) in vec2 aUV;
layout(std140, binding=63) uniform Params {
    mat4 uView;
    mat4 uProj;
    float uUseNormal;
    float uUseColor;
    float uFlipGreen;
    float uMatcapContrast;
};
out vec3 vN;
out vec3 vT;
out float vSign;
out vec2 vUV;
void main() {
    // The view is a pure rotation (plus a move), so tangent frames turn with it intact.
    mat3 m = mat3(uView);
    vN = m * aNorm;
    vT = m * aTan.xyz;
    vSign = aTan.w;
    vUV = aUV;
    gl_Position = uProj * (uView * vec4(aPos, 1.0));
}
)";

static const char* baked_frag_src = R"(
#version 430 core
in vec3 vN;
in vec3 vT;
in float vSign;
in vec2 vUV;
out vec4 fragColor;
layout(std140, binding=63) uniform Params {
    mat4 uView;
    mat4 uProj;
    float uUseNormal;
    float uUseColor;
    float uFlipGreen;
    float uMatcapContrast;
};
layout(binding=0) uniform sampler2D uColorMap;
layout(binding=2) uniform sampler2D uNormalMap;
void main() {
    // UV v runs up (OBJ), the maps' row 0 is the top: texture t = 1 - v.
    vec2 st = vec2(vUV.x, 1.0 - vUV.y);
    vec4 cs = texture(uColorMap, st);
    vec3 tn = texture(uNormalMap, st).rgb * 2.0 - 1.0;
    if (uFlipGreen > 0.5) tn.y = -tn.y;
    vec3 B = vSign * cross(vN, vT);
    vec3 n = normalize(vN);
    if (uUseNormal > 0.5) n = normalize(tn.x * vT + tn.y * B + tn.z * vN);
    // The sculpt's matcap (matcap_frag_src), without mask, tint or flat shading.
    float rim = 1.0 - abs(n.z);
    float rim2 = rim * rim;
    float top = n.y * 0.5 + 0.5;
    float val_flat = (0.35 + 0.45 * top + 0.15 * (1.0 - rim2)) * (1.0 - rim2 * 0.3);
    vec3 L = normalize(vec3(-0.30, 0.62, 0.72));
    float key = mix(0.35, 1.0, max(dot(n, L), 0.0));
    key *= key;
    float fill = n.y * 0.5 + 0.5;
    float val_key = (0.05 + 0.66 * key + 0.14 * fill) * (1.0 - rim2 * 0.45);
    float val = mix(val_flat, val_key, uMatcapContrast);
    vec3 H = normalize(L + vec3(0.0, 0.0, 1.0));
    float spec = pow(max(dot(n, H), 0.0), 90.0) * 0.16 * uMatcapContrast;
    vec3 alb = uUseColor > 0.5 ? cs.rgb : vec3(1.0);
    fragColor = vec4(vec3(val) * alb + vec3(spec), 1.0);
}
)";

static const char* baked_wgsl_src = R"WGSL(
struct Params {
    view: mat4x4<f32>,
    proj: mat4x4<f32>,
    use_normal: f32,
    use_color: f32,
    flip_green: f32,
    matcap_contrast: f32,
};
@group(0) @binding(63) var<uniform> P: Params;
@group(0) @binding(0) var color_tex: texture_2d<f32>;
@group(0) @binding(1) var color_smp: sampler;
@group(0) @binding(2) var normal_tex: texture_2d<f32>;
@group(0) @binding(3) var normal_smp: sampler;
struct VSOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) nrm: vec3<f32>,
    @location(1) tng: vec3<f32>,
    @location(2) sgn: f32,
    @location(3) uv: vec2<f32>,
};
@vertex
fn vs_main(@location(0) aPos: vec3<f32>, @location(1) aNorm: vec3<f32>,
           @location(2) aTan: vec4<f32>, @location(3) aUV: vec2<f32>) -> VSOut {
    var o: VSOut;
    let m = mat3x3<f32>(P.view[0].xyz, P.view[1].xyz, P.view[2].xyz);
    o.nrm = m * aNorm;
    o.tng = m * aTan.xyz;
    o.sgn = aTan.w;
    o.uv = aUV;
    o.pos = P.proj * (P.view * vec4<f32>(aPos, 1.0));
    return o;
}
@fragment
fn fs_main(in: VSOut) -> @location(0) vec4<f32> {
    // See the GLSL twin. Both maps are sampled up front: textureSample must sit in
    // uniform control flow, and the toggles below are only choices.
    let st = vec2<f32>(in.uv.x, 1.0 - in.uv.y);
    let cs = textureSample(color_tex, color_smp, st);
    let ms = textureSample(normal_tex, normal_smp, st);
    var tn = ms.rgb * 2.0 - vec3<f32>(1.0);
    let flip = P.flip_green > 0.5;
    if (flip) { tn.y = -tn.y; }
    let bt = in.sgn * cross(in.nrm, in.tng);
    var n = normalize(in.nrm);
    let mapped = P.use_normal > 0.5;
    if (mapped) { n = normalize(tn.x * in.tng + tn.y * bt + tn.z * in.nrm); }
    let rim = 1.0 - abs(n.z);
    let rim2 = rim * rim;
    let top = n.y * 0.5 + 0.5;
    let val_flat = (0.35 + 0.45 * top + 0.15 * (1.0 - rim2)) * (1.0 - rim2 * 0.3);
    let L = normalize(vec3<f32>(-0.30, 0.62, 0.72));
    var key = mix(0.35, 1.0, max(dot(n, L), 0.0));
    key = key * key;
    let fill = n.y * 0.5 + 0.5;
    let val_key = (0.05 + 0.66 * key + 0.14 * fill) * (1.0 - rim2 * 0.45);
    let val = mix(val_flat, val_key, P.matcap_contrast);
    let H = normalize(L + vec3<f32>(0.0, 0.0, 1.0));
    let spec = pow(max(dot(n, H), 0.0), 90.0) * 0.16 * P.matcap_contrast;
    var alb = vec3<f32>(1.0);
    let painted = P.use_color > 0.5;
    if (painted) { alb = cs.rgb; }
    return vec4<f32>(vec3<f32>(val) * alb + vec3<f32>(spec), 1.0);
}
)WGSL";

// Pick MRT: writes depth@0 + id@2, but the pipeline declares all 4 screen-target
// attachments, so the fragment must output all 4 (WebGPU rejects partial writes).
static const char* pick_wgsl_src = R"WGSL(
struct Params { view: mat4x4<f32>, proj: mat4x4<f32>, entity_id: u32 };
@group(0) @binding(63) var<uniform> P: Params;
struct VSOut { @builtin(position) pos: vec4<f32>, @location(0) depth: f32 };
@vertex
fn vs_main(@location(0) aPos: vec3<f32>) -> VSOut {
    var o: VSOut;
    let viewPos = P.view * vec4<f32>(aPos, 1.0);
    o.depth = -viewPos.z;
    o.pos = P.proj * viewPos;
    return o;
}
struct FSOut {
    @location(0) depth: f32,
    @location(1) nrm: vec4<f32>,
    @location(2) id: u32,
    @location(3) bary: vec2<f32>,
};
@fragment
fn fs_main(in: VSOut) -> FSOut {
    var o: FSOut;
    o.depth = in.depth;
    o.nrm = vec4<f32>(0.0, 0.0, 0.0, 0.0);
    o.id = P.entity_id;
    o.bary = vec2<f32>(0.0, 0.0);
    return o;
}
)WGSL";

static const char* pick_inst_wgsl_src = R"WGSL(
struct Params { view: mat4x4<f32>, proj: mat4x4<f32>, entity_id: u32 };
@group(0) @binding(63) var<uniform> P: Params;
struct VSOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) depth: f32,
    @location(1) @interpolate(flat) id: u32,
};
@vertex
fn vs_main(@location(0) aPos: vec3<f32>, @location(3) aCopy: vec2<f32>,
           @location(5) aRow0: vec4<f32>, @location(6) aRow1: vec4<f32>, @location(7) aRow2: vec4<f32>) -> VSOut {
    var o: VSOut;
    let p = vec4<f32>(aPos, 1.0);
    let viewPos = P.view * vec4<f32>(dot(aRow0, p), dot(aRow1, p), dot(aRow2, p), 1.0);
    o.depth = -viewPos.z;
    o.id = u32(aCopy.x + 0.5);
    o.pos = P.proj * viewPos;
    return o;
}
struct FSOut {
    @location(0) depth: f32,
    @location(1) nrm: vec4<f32>,
    @location(2) id: u32,
    @location(3) bary: vec2<f32>,
};
@fragment
fn fs_main(in: VSOut) -> FSOut {
    var o: FSOut;
    o.depth = in.depth;
    o.nrm = vec4<f32>(0.0, 0.0, 0.0, 0.0);
    o.id = in.id;
    o.bary = vec2<f32>(0.0, 0.0);
    return o;
}
)WGSL";

static const char* cursor_wgsl_src = R"WGSL(
struct Params {
    center: vec2<f32>,
    screenSize: vec2<f32>,
    normal: vec3<f32>,    radius: f32,
    camRight: vec3<f32>,  baseThick: f32,
    camUp: vec3<f32>,     frontBoost: f32,
    camFwd: vec3<f32>,    _pad0: f32,
    color: vec4<f32>,
};
@group(0) @binding(63) var<uniform> P: Params;
struct VSOut { @builtin(position) pos: vec4<f32>, @location(0) front: f32 };
@vertex
fn vs_main(@location(0) aLocal: vec2<f32>, @location(1) aOuter: f32) -> VSOut {
    var o: VSOut;
    let N = normalize(P.normal);
    let r = select(P.camUp, P.camRight, abs(dot(P.camRight, N)) < 0.95);
    let U = normalize(r - dot(r, N) * N);
    let V = cross(N, U);
    var u_screen = vec2<f32>(dot(U, P.camRight), -dot(U, P.camUp));
    var v_screen = vec2<f32>(dot(V, P.camRight), -dot(V, P.camUp));
    let MIN_VIS = 0.18;
    let u_len = length(u_screen);
    let v_len = length(v_screen);
    if (u_len < MIN_VIS) {
        if (u_len > 1e-5) {
            u_screen = u_screen * (MIN_VIS / u_len);
        } else {
            let vn = normalize(v_screen);
            u_screen = MIN_VIS * vec2<f32>(-vn.y, vn.x);
        }
    }
    if (v_len < MIN_VIS) {
        if (v_len > 1e-5) {
            v_screen = v_screen * (MIN_VIS / v_len);
        } else {
            let un = normalize(u_screen);
            v_screen = MIN_VIS * vec2<f32>(-un.y, un.x);
        }
    }
    let ellipse_rim = u_screen * aLocal.x + v_screen * aLocal.y;
    let dpos_dt = -u_screen * aLocal.y + v_screen * aLocal.x;
    var outward = vec2<f32>(-dpos_dt.y, dpos_dt.x);
    if (dot(outward, ellipse_rim) < 0.0) { outward = -outward; }
    let out_len = length(outward);
    outward = select(vec2<f32>(1.0, 0.0), outward / out_len, out_len > 1e-6);
    let rim_world = U * aLocal.x + V * aLocal.y;
    o.front = -dot(rim_world, P.camFwd);
    let tFront = clamp(o.front, 0.0, 1.0);
    let halfThick = (P.baseThick + P.frontBoost * tFront) * 0.5;
    let screen = P.center + ellipse_rim * P.radius + outward * (aOuter - 0.5) * 2.0 * halfThick;
    var ndc = (screen / P.screenSize) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    o.pos = vec4<f32>(ndc, 0.0, 1.0);
    return o;
}
@fragment
fn fs_main(in: VSOut) -> @location(0) vec4<f32> {
    let t = clamp(in.front * 0.5 + 0.5, 0.0, 1.0);
    let bright = mix(0.78, 1.12, t);
    let a = P.color.a * mix(0.82, 1.0, t);
    return vec4<f32>(P.color.rgb * bright, a);
}
)WGSL";

static const char* crosshair_wgsl_src = R"WGSL(
struct Params { center: vec2<f32>, screenSize: vec2<f32>, color: vec4<f32> };
@group(0) @binding(63) var<uniform> P: Params;
@vertex
fn vs_main(@location(0) aPos: vec2<f32>) -> @builtin(position) vec4<f32> {
    let screen = P.center + aPos;
    var ndc = (screen / P.screenSize) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    return vec4<f32>(ndc, 0.0, 1.0);
}
@fragment
fn fs_main() -> @location(0) vec4<f32> { return P.color; }
)WGSL";

static const char* cursor_shadow_wgsl_src = R"WGSL(
struct Params {
    center: vec2<f32>,
    radius: f32,           _pad0: f32,
    screenSize: vec2<f32>, _pad1: vec2<f32>,
    color: vec4<f32>,
};
@group(0) @binding(63) var<uniform> P: Params;
struct VSOut { @builtin(position) pos: vec4<f32>, @location(0) dist: f32 };
@vertex
fn vs_main(@location(0) aPos: vec2<f32>) -> VSOut {
    var o: VSOut;
    o.dist = length(aPos);
    let screen = P.center + aPos * P.radius;
    var ndc = (screen / P.screenSize) * 2.0 - 1.0;
    ndc.y = -ndc.y;
    o.pos = vec4<f32>(ndc, 0.0, 1.0);
    return o;
}
@fragment
fn fs_main(in: VSOut) -> @location(0) vec4<f32> {
    let edge = 1.0 - smoothstep(0.72, 1.0, in.dist);
    let core = 0.55 + 0.45 * smoothstep(0.0, 0.55, in.dist);
    let a = P.color.a * edge * core;
    return vec4<f32>(P.color.rgb, a);
}
)WGSL";

static const char* screen_buf_wgsl_src = R"WGSL(
struct Params { view: mat4x4<f32>, proj: mat4x4<f32> };
@group(0) @binding(63) var<uniform> P: Params;
@group(0) @binding(10) var<storage, read> s_idx: array<u32>;
@group(0) @binding(11) var<storage, read> s_pos: array<f32>;
@group(0) @binding(12) var<storage, read> s_nrm: array<f32>;
struct VSOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) nrmWorld: vec3<f32>,
    @location(1) depth: f32,
    @location(2) @interpolate(flat) triID: u32,
    @location(3) bary: vec2<f32>,
};
@vertex
fn vs_main(@builtin(vertex_index) cid: u32) -> VSOut {
    var o: VSOut;
    let v = s_idx[cid];
    let aPos = vec3<f32>(s_pos[3u * v], s_pos[3u * v + 1u], s_pos[3u * v + 2u]);
    let aNorm = vec3<f32>(s_nrm[3u * v], s_nrm[3u * v + 1u], s_nrm[3u * v + 2u]);
    let viewPos = P.view * vec4<f32>(aPos, 1.0);
    // Twin of the GL guard: a zero (or bad) normal is written as zero, never
    // normalized into NaN. Plain if/else, not select() (Tint, see CONVENTIONS.md).
    let nl2 = dot(aNorm, aNorm);
    o.nrmWorld = vec3<f32>(0.0, 0.0, 0.0);
    if (nl2 > 1e-20) {
        o.nrmWorld = aNorm * inverseSqrt(nl2);
    }
    o.depth = -viewPos.z;
    o.triID = cid / 3u;
    // Corner 0 = (1,0), 1 = (0,1), 2 = (0,0).
    let corner = cid % 3u;
    let is0 = corner == 0u;
    let is1 = corner == 1u;
    o.bary = vec2<f32>(select(0.0, 1.0, is0), select(0.0, 1.0, is1));
    o.pos = P.proj * viewPos;
    return o;
}
struct FSOut {
    @location(0) depth: f32,
    @location(1) nrm: vec4<f32>,
    @location(2) triID: u32,
    @location(3) bary: vec2<f32>,
};
@fragment
fn fs_main(in: VSOut) -> FSOut {
    var o: FSOut;
    o.depth = in.depth;
    let fl2 = dot(in.nrmWorld, in.nrmWorld);
    var fn_ = vec3<f32>(0.0, 0.0, 0.0);
    if (fl2 > 1e-12) {
        fn_ = in.nrmWorld * inverseSqrt(fl2);
    }
    o.nrm = vec4<f32>(fn_, 1.0);
    o.triID = in.triID;
    o.bary = in.bary;
    return o;
}
)WGSL";

static const char* debug_wgsl_src = R"WGSL(
struct Params {
    view: mat4x4<f32>, proj: mat4x4<f32>,
    viewport: vec2<f32>, half_w: f32, bias: f32,
};
@group(0) @binding(63) var<uniform> P: Params;
@group(0) @binding(0) var<storage, read> vpos: array<f32>;
@group(0) @binding(1) var<storage, read> eidx: array<u32>;
struct VSOut { @builtin(position) pos: vec4<f32>, @location(0) lat: f32 };
@vertex
fn vs_main(@builtin(vertex_index) vid: u32) -> VSOut {
    let e = vid / 6u;
    let c = vid % 6u;
    let ia = eidx[e*2u+0u]; let ib = eidx[e*2u+1u];
    let ca = P.proj * P.view * vec4<f32>(vpos[ia*3u], vpos[ia*3u+1u], vpos[ia*3u+2u], 1.0);
    let cb = P.proj * P.view * vec4<f32>(vpos[ib*3u], vpos[ib*3u+1u], vpos[ib*3u+2u], 1.0);
    let sa = (ca.xy / ca.w * 0.5 + vec2<f32>(0.5)) * P.viewport;
    let sb = (cb.xy / cb.w * 0.5 + vec2<f32>(0.5)) * P.viewport;
    let d  = sb - sa;
    let n  = vec2<f32>(-d.y, d.x) / max(length(d), 1e-4);
    // 6 verts -> 2 tris over ribbon corners 0:A+ 1:A- 2:B+ 3:B-
    var corner = 2u;
    if (c == 0u) { corner = 0u; }
    else if (c == 1u || c == 4u) { corner = 1u; }
    else if (c == 5u) { corner = 3u; }
    let atB  = corner >= 2u;
    var side = 1.0;
    if (corner == 1u || corner == 3u) { side = -1.0; }
    var clip = ca; var sp = sa;
    if (atB) { clip = cb; sp = sb; }
    sp = sp + n * (side * P.half_w);
    let ndc = sp / P.viewport * 2.0 - vec2<f32>(1.0);
    var o: VSOut;
    o.pos = vec4<f32>(ndc * clip.w, clip.z - P.bias * clip.w, clip.w);
    o.lat = side;
    return o;
}
@fragment
fn fs_main(in: VSOut) -> @location(0) vec4<f32> {
    let aa = clamp((1.0 - abs(in.lat)) * P.half_w, 0.0, 1.0);
    return vec4<f32>(0.08, 0.33, 0.42, aa);
}
)WGSL";

static const char* ov_line_wgsl_src = R"WGSL(
struct Params {
    view: mat4x4<f32>, proj: mat4x4<f32>,
    viewport: vec2<f32>, half_w: f32, bias: f32,
};
@group(0) @binding(63) var<uniform> P: Params;
@group(0) @binding(0) var<storage, read> seg: array<f32>;
struct VSOut {
    @builtin(position) pos: vec4<f32>,
    @location(0) col: vec4<f32>,
    @location(1) lat: f32,
    @location(2) hw: f32,
};
fn lifted(z: f32, pull: f32) -> f32 {
    let ortho = P.proj[3][3] > 0.5;
    if (ortho) { return z + pull; }
    return min(z + pull, z * 0.1);
}
@vertex
fn vs_main(@builtin(vertex_index) vid: u32) -> VSOut {
    let e = vid / 6u;
    let c = vid % 6u;
    let s = e * 10u;
    let va = P.view * vec4<f32>(seg[s], seg[s+1u], seg[s+2u], 1.0);
    let vb = P.view * vec4<f32>(seg[s+3u], seg[s+4u], seg[s+5u], 1.0);
    let pull = seg[s+8u];
    let hw = seg[s+7u] * 0.5 + 0.5;
    let ca = P.proj * va;
    let cb = P.proj * vb;
    let pa = P.proj * vec4<f32>(va.xy, lifted(va.z, pull), 1.0);
    let pb = P.proj * vec4<f32>(vb.xy, lifted(vb.z, pull), 1.0);
    let sa = (ca.xy / ca.w * 0.5 + vec2<f32>(0.5)) * P.viewport;
    let sb = (cb.xy / cb.w * 0.5 + vec2<f32>(0.5)) * P.viewport;
    let d  = sb - sa;
    let n  = vec2<f32>(-d.y, d.x) / max(length(d), 1e-4);
    var corner = 2u;
    if (c == 0u) { corner = 0u; }
    else if (c == 1u || c == 4u) { corner = 1u; }
    else if (c == 5u) { corner = 3u; }
    let atB = corner >= 2u;
    var side = 1.0;
    if (corner == 1u || corner == 3u) { side = -1.0; }
    var clip = ca; var pc = pa; var sp = sa;
    if (atB) { clip = cb; pc = pb; sp = sb; }
    sp = sp + n * (side * hw);
    let ndc = sp / P.viewport * 2.0 - vec2<f32>(1.0);
    var o: VSOut;
    o.pos = vec4<f32>(ndc * clip.w, max(pc.z / pc.w, 0.0001) * clip.w, clip.w);
    o.col = unpack4x8unorm(bitcast<u32>(seg[s+6u]));
    o.lat = side;
    o.hw = hw;
    return o;
}
@fragment
fn fs_main(in: VSOut) -> @location(0) vec4<f32> {
    let aa = clamp((1.0 - abs(in.lat)) * in.hw, 0.0, 1.0);
    return vec4<f32>(in.col.rgb, in.col.a * aa);
}
)WGSL";

static const char* ov_tri_wgsl_src = R"WGSL(
struct Params {
    view: mat4x4<f32>, proj: mat4x4<f32>,
    viewport: vec2<f32>, half_w: f32, bias: f32,
};
@group(0) @binding(63) var<uniform> P: Params;
@group(0) @binding(0) var<storage, read> tv: array<f32>;
struct VSOut { @builtin(position) pos: vec4<f32>, @location(0) col: vec4<f32> };
fn lifted(z: f32, pull: f32) -> f32 {
    let ortho = P.proj[3][3] > 0.5;
    if (ortho) { return z + pull; }
    return min(z + pull, z * 0.1);
}
@vertex
fn vs_main(@builtin(vertex_index) vid: u32) -> VSOut {
    let s = vid * 5u;
    let v = P.view * vec4<f32>(tv[s], tv[s+1u], tv[s+2u], 1.0);
    let c = P.proj * v;
    let p = P.proj * vec4<f32>(v.xy, lifted(v.z, tv[s+4u]), 1.0);
    var o: VSOut;
    o.pos = vec4<f32>(c.xy, max(p.z / p.w, 0.0001) * c.w, c.w);
    o.col = unpack4x8unorm(bitcast<u32>(tv[s+3u]));
    return o;
}
@fragment
fn fs_main(in: VSOut) -> @location(0) vec4<f32> {
    return in.col;
}
)WGSL";

// ---- Renderer ----

Renderer::Renderer()
    : debug_edge_count(0)
    , debug_edge_src_tris(0)
    , debug_mesh_radius(1.0f)
    , screen_tri_count(0)
    , initialized(false)
{}

Renderer::~Renderer() {
    gpu::release_buffer(vbo_pos);
    gpu::release_buffer(vbo_norm);
    gpu::release_buffer(vbo_mask);
    gpu::release_buffer(vbo_color);
    gpu::release_buffer(ssbo_paint_layer);
    gpu::release_buffer(vbo_density);
    gpu::release_buffer(ebo);
    gpu::release_render_pipeline(bg_pipeline);
    gpu::release_buffer(bg_vbuf);
    gpu::release_render_pipeline(matcap_pipeline);
    gpu::release_render_pipeline(matcap_inst_pipeline);
    gpu::release_render_pipeline(matcap_ghost_pipeline);
    gpu::release_render_pipeline(matcap_inst_ghost_pipeline);
    gpu::release_buffer(matcap_ubo);
    gpu::release_render_pipeline(baked_pipeline);
    gpu::release_render_pipeline(textured_pipeline);
    gpu::release_buffer(textured_ubo);
    free_textured(active_textured);
    gpu::release_buffer(baked_ubo);
    gpu::release_buffer(baked_pos);
    gpu::release_buffer(baked_nrm);
    gpu::release_buffer(baked_tan);
    gpu::release_buffer(baked_uv);
    gpu::release_texture(baked_color_tex);
    gpu::release_texture(baked_normal_tex);
    gpu::release_render_pipeline(cursor_pipeline);
    gpu::release_render_pipeline(shadow_pipeline);
    gpu::release_render_pipeline(crosshair_pipeline);
    gpu::release_buffer(cursor_vbuf);
    gpu::release_buffer(shadow_vbuf);
    gpu::release_buffer(crosshair_vbuf);
    gpu::release_buffer(cursor_ubo);
    gpu::release_buffer(shadow_ubo);
    gpu::release_buffer(crosshair_ubo);
    gpu::release_render_pipeline(debug_edge_pipeline);
    gpu::release_buffer(debug_edge_ubo);
    gpu::release_buffer(debug_edge_vbo);
    gpu::release_render_pipeline(ov_line_depth);
    gpu::release_render_pipeline(ov_line_xray);
    gpu::release_render_pipeline(ov_tri_pipeline);
    gpu::release_buffer(ov_ubo);
    gpu::release_buffer(ov_seg_buf);
    gpu::release_buffer(ov_tri_buf);
    gpu::release_render_pipeline(pick_pipeline);
    gpu::release_render_pipeline(pick_inst_pipeline);
    for (auto& g : pick_inst_bgs) gpu::release_bind_group(g);
    pick_inst_bgs.clear();
    for (auto& bg : pick_bgs) gpu::release_bind_group(bg);
    for (auto& ubo : pick_ubos) gpu::release_buffer(ubo);
    gpu::release_offscreen_target(screen_target);
    gpu::release_render_pipeline(screen_pipeline);
    gpu::release_buffer(screen_ubo);
}

void Renderer::init() {
    gpu_dev = gpu::app_device();

    // Background gradient quad — first render program on the gpu:: seam.
    {
        gpu::VertexAttr attrs[] = {{ 0, gpu::VertexFormat::F32x2, 0, 0 }};
        gpu::VertexSlot slots[] = {{ 2 * sizeof(float) }};
        gpu::RenderPipelineDesc d;
        d.shaders.wgsl = bg_wgsl_src;
        d.shaders.vert_glsl = bg_vert_src;
        d.shaders.frag_glsl = bg_frag_src;
        d.attrs = attrs; d.attr_count = 1;
        d.slots = slots; d.slot_count = 1;
        d.topology = gpu::Topology::TriangleStrip;
        // depth_test off (bg writes no depth), but depth_write=true so set_pipeline
        // leaves GL's depthMask at its default TRUE for the still-raw draw_mesh that
        // follows — those paths assume the default and never reset the mask.
        d.depth_test = false; d.depth_write = true;
        bg_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!bg_pipeline.handle) std::fprintf(stderr, "[renderer] bg pipeline failed\n");
        else std::printf("[renderer] bg pipeline compiled (gpu:: seam)\n");

        float quad[] = { -1,-1, 1,-1, -1,1, 1,1 };
        bg_vbuf = gpu::create_buffer(gpu_dev, quad, sizeof(quad), gpu::Usage::Vertex);
    }

    // Matcap shader — on the gpu:: seam. Four separate tightly-packed vertex
    // buffers (pos/norm/mask/color) at locations 0/1/2/4, a std140 Params UBO at
    // binding 63, depth-tested. Shared by the active mesh (draw_mesh) and the
    // inactive display entities (draw_display).
    {
        gpu::VertexAttr attrs[] = {
            { 0, gpu::VertexFormat::F32x3,     0, 0 },  // aPos    <- slot 0
            { 1, gpu::VertexFormat::F32x3,     1, 0 },  // aNorm   <- slot 1
            { 2, gpu::VertexFormat::F32,       2, 0 },  // aMask   <- slot 2
            { 4, gpu::VertexFormat::U8x4_norm, 3, 0 },  // aColor  <- slot 3
        };
        gpu::VertexSlot slots[] = {
            { 3 * sizeof(float) }, { 3 * sizeof(float) },
            { 1 * sizeof(float) }, { 4 },
        };
        gpu::BindEntry binds[] = {{ 63, gpu::Bind::Uniform, sizeof(MatcapParamsGPU) }};
        gpu::RenderPipelineDesc d;
        const std::string wgsl = std::string(matcap_wgsl_head) + matcap_wgsl_vert + matcap_wgsl_frag;
        d.shaders.wgsl = wgsl.c_str();
        d.shaders.vert_glsl = matcap_vert_src;
        d.shaders.frag_glsl = matcap_frag_src;
        d.attrs = attrs; d.attr_count = 4;
        d.slots = slots; d.slot_count = 4;
        d.binds = binds; d.bind_count = 1;
        d.topology = gpu::Topology::Triangles;
        d.depth_test = true; d.depth_write = true;
        matcap_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!matcap_pipeline.handle) std::fprintf(stderr, "[renderer] matcap pipeline failed\n");
        else std::printf("[renderer] matcap pipeline compiled (gpu:: seam)\n");
        matcap_ubo = gpu::create_buffer(gpu_dev, nullptr, sizeof(MatcapParamsGPU), gpu::Usage::Uniform);
        // Cut meshes and ghosts: the same, blended over the rest. No depth write, so their far side shows through.
        d.blend = true; d.depth_write = false;
        matcap_ghost_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        d.blend = false; d.depth_write = true;

        // Copies: the same four buffers, and one CopyGpu per instance in slot 4.
        gpu::VertexAttr iattrs[] = {
            attrs[0], attrs[1], attrs[2], attrs[3],
            { 5, gpu::VertexFormat::F32x4, 4, 0 },
            { 6, gpu::VertexFormat::F32x4, 4, 16 },
            { 7, gpu::VertexFormat::F32x4, 4, 32 },
            { 3, gpu::VertexFormat::F32x2, 4, 48 },   // id, unselected tint
        };
        gpu::VertexSlot islots[] = { slots[0], slots[1], slots[2], slots[3], { sizeof(CopyGpu), true } };
        const std::string iwgsl = std::string(matcap_wgsl_head) + matcap_wgsl_inst_vert + matcap_wgsl_frag;
        d.shaders.wgsl = iwgsl.c_str();
        d.shaders.vert_glsl = matcap_inst_vert_src;
        d.attrs = iattrs; d.attr_count = 8;
        d.slots = islots; d.slot_count = 5;
        matcap_inst_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        d.blend = true; d.depth_write = false;
        matcap_inst_ghost_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!matcap_inst_pipeline.handle || !matcap_ghost_pipeline.handle || !matcap_inst_ghost_pipeline.handle)
            std::fprintf(stderr, "[renderer] matcap (copies, ghosts) pipeline failed\n");
    }

    // Textured twin: no vertex buffers, everything read by index from storage.
    {
        gpu::BindEntry binds[] = {
            { 63, gpu::Bind::Uniform, sizeof(MatcapParamsGPU) },
            { 62, gpu::Bind::Uniform, 16 },
            { 10, gpu::Bind::StorageRead, 0 }, { 11, gpu::Bind::StorageRead, 0 },
            { 12, gpu::Bind::StorageRead, 0 }, { 13, gpu::Bind::StorageRead, 0 },
            { 14, gpu::Bind::StorageRead, 0 }, { 15, gpu::Bind::StorageRead, 0 },
        };
        gpu::RenderPipelineDesc d;
        d.shaders.wgsl = textured_wgsl_src;
        d.shaders.vert_glsl = textured_vert_src;
        d.shaders.frag_glsl = textured_frag_src;
        d.binds = binds; d.bind_count = 8;
        d.topology = gpu::Topology::Triangles;
        d.depth_test = true; d.depth_write = true;
        d.sampled_texture = true; d.sampled_texture2 = true;
        textured_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!textured_pipeline.handle) std::fprintf(stderr, "[renderer] textured pipeline failed\n");
        else std::printf("[renderer] textured pipeline compiled (gpu:: seam)\n");
        textured_ubo = gpu::create_buffer(gpu_dev, nullptr, 16, gpu::Usage::Uniform);
    }

    // Bake preview (UV mode): pos/norm/tangent/uv soup, both maps sampled.
    {
        gpu::VertexAttr attrs[] = {
            { 0, gpu::VertexFormat::F32x3, 0, 0 },
            { 1, gpu::VertexFormat::F32x3, 1, 0 },
            { 2, gpu::VertexFormat::F32x4, 2, 0 },
            { 3, gpu::VertexFormat::F32x2, 3, 0 },
        };
        gpu::VertexSlot slots[] = {
            { 3 * sizeof(float) }, { 3 * sizeof(float) }, { 4 * sizeof(float) }, { 2 * sizeof(float) },
        };
        gpu::BindEntry binds[] = {{ 63, gpu::Bind::Uniform, sizeof(BakedParamsGPU) }};
        gpu::RenderPipelineDesc d;
        d.shaders.wgsl = baked_wgsl_src;
        d.shaders.vert_glsl = baked_vert_src;
        d.shaders.frag_glsl = baked_frag_src;
        d.attrs = attrs; d.attr_count = 4;
        d.slots = slots; d.slot_count = 4;
        d.binds = binds; d.bind_count = 1;
        d.topology = gpu::Topology::Triangles;
        d.depth_test = true; d.depth_write = true;
        d.sampled_texture = true; d.sampled_texture2 = true;
        baked_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!baked_pipeline.handle) std::fprintf(stderr, "[renderer] baked pipeline failed\n");
        else std::printf("[renderer] baked pipeline compiled (gpu:: seam)\n");
        baked_ubo = gpu::create_buffer(gpu_dev, nullptr, sizeof(BakedParamsGPU), gpu::Usage::Uniform);
    }

    // Entity-id pick pass — on the gpu:: seam. One pos attribute (slot 0) + a
    // view/proj/entity-id UBO; writes depth (att 0) + id (att 2) into the screen
    // offscreen target. Depth-tested, no blend.
    {
        gpu::VertexAttr attrs[] = {{ 0, gpu::VertexFormat::F32x3, 0, 0 }};
        gpu::VertexSlot slots[] = {{ 3 * sizeof(float) }};
        gpu::BindEntry binds[] = {{ 63, gpu::Bind::Uniform, sizeof(PickParamsGPU) }};
        gpu::RenderPipelineDesc d;
        d.shaders.wgsl = pick_wgsl_src;
        d.shaders.vert_glsl = pick_vert_src;
        d.shaders.frag_glsl = pick_frag_src;
        d.attrs = attrs; d.attr_count = 1;
        d.slots = slots; d.slot_count = 1;
        d.binds = binds; d.bind_count = 1;
        d.topology = gpu::Topology::Triangles;
        d.depth_test = true; d.depth_write = true; d.blend = false;
        // Offscreen MRT signature: same 4 attachments as the screen target it draws
        // into (it only writes depth@0 + id@2, but WebGPU pipelines must match the
        // pass's full attachment set). GL ignores these.
        static const gpu::TexFormat pick_targets[] = {
            gpu::TexFormat::R32F, gpu::TexFormat::RGB16F,
            gpu::TexFormat::R32UI, gpu::TexFormat::RG16F };
        d.color_targets = pick_targets; d.color_target_count = 4;
        pick_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!pick_pipeline.handle) std::fprintf(stderr, "[renderer] pick pipeline failed\n");
        else std::printf("[renderer] pick pipeline compiled (gpu:: seam)\n");
        gpu::VertexAttr iattrs[] = {
            attrs[0],
            { 5, gpu::VertexFormat::F32x4, 1, 0 },
            { 6, gpu::VertexFormat::F32x4, 1, 16 },
            { 7, gpu::VertexFormat::F32x4, 1, 32 },
            { 3, gpu::VertexFormat::F32x2, 1, 48 },
        };
        gpu::VertexSlot islots[] = { slots[0], { sizeof(CopyGpu), true } };
        d.shaders.wgsl = pick_inst_wgsl_src;
        d.shaders.vert_glsl = pick_inst_vert_src;
        d.shaders.frag_glsl = pick_inst_frag_src;
        d.attrs = iattrs; d.attr_count = 5;
        d.slots = islots; d.slot_count = 2;
        pick_inst_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!pick_inst_pipeline.handle) std::fprintf(stderr, "[renderer] pick (copies) pipeline failed\n");
        // Per-draw pick UBOs + bind groups are created lazily in pick_draw.
    }

    // Mesh buffers vbo_pos/vbo_norm/ebo (Step 1) and vbo_mask/vbo_color (Step 3a) are
    // all owned gpu::Buffers created lazily on first upload_mesh. The draw-time VAO
    // lives on each render pipeline (seam), so the renderer owns none.

    // Brush-cursor overlays — on the gpu:: seam. Three pipelines, each with static
    // camera-independent geometry (built once here) + a std140 Params UBO updated
    // per draw. All blend, no depth test; depth_write=true keeps GL's depthMask at
    // its default TRUE (same reasoning as bg_pipeline) — no depth is actually
    // written since depth_test is off.
    {
        // Ring — unit-circle triangle strip: SEGS+1 (inner,outer) vertex pairs.
        std::vector<float> ring; ring.reserve((CURSOR_SEGS + 1) * 2 * 3);
        for (int i = 0; i <= CURSOR_SEGS; i++) {
            float a = 2.0f * 3.14159265f * (float)i / (float)CURSOR_SEGS;
            float cs = std::cos(a), sn = std::sin(a);
            ring.push_back(cs); ring.push_back(sn); ring.push_back(0.0f); // inner rim
            ring.push_back(cs); ring.push_back(sn); ring.push_back(1.0f); // outer rim
        }
        cursor_vbuf = gpu::create_buffer(gpu_dev, ring.data(),
                                         ring.size() * sizeof(float), gpu::Usage::Vertex);
        gpu::VertexAttr attrs[] = {
            { 0, gpu::VertexFormat::F32x2, 0, 0 },              // aLocal (cos,sin)
            { 1, gpu::VertexFormat::F32,   0, 2 * sizeof(float) }, // aOuter
        };
        gpu::VertexSlot slots[] = {{ 3 * sizeof(float) }};
        gpu::BindEntry binds[] = {{ 63, gpu::Bind::Uniform, sizeof(CursorParamsGPU) }};
        gpu::RenderPipelineDesc d;
        d.shaders.wgsl = cursor_wgsl_src;
        d.shaders.vert_glsl = cursor_vert_src;
        d.shaders.frag_glsl = cursor_frag_src;
        d.attrs = attrs; d.attr_count = 2;
        d.slots = slots; d.slot_count = 1;
        d.binds = binds; d.bind_count = 1;
        d.topology = gpu::Topology::TriangleStrip;
        d.depth_test = false; d.depth_write = true; d.blend = true;
        cursor_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!cursor_pipeline.handle) std::fprintf(stderr, "[renderer] cursor pipeline failed\n");
        else std::printf("[renderer] cursor pipeline compiled (gpu:: seam)\n");
        cursor_ubo = gpu::create_buffer(gpu_dev, nullptr, sizeof(CursorParamsGPU), gpu::Usage::Uniform);
    }
    {
        // Footprint disc — unit triangle LIST (fan converted: WebGPU has no fan).
        // Per segment: (centre, rim[i], rim[i+1]).
        std::vector<float> disc; disc.reserve(CURSOR_SEGS * 3 * 2);
        for (int i = 0; i < CURSOR_SEGS; i++) {
            float a0 = 2.0f * 3.14159265f * (float)i / (float)CURSOR_SEGS;
            float a1 = 2.0f * 3.14159265f * (float)(i + 1) / (float)CURSOR_SEGS;
            disc.push_back(0.0f);        disc.push_back(0.0f);
            disc.push_back(std::cos(a0)); disc.push_back(std::sin(a0));
            disc.push_back(std::cos(a1)); disc.push_back(std::sin(a1));
        }
        shadow_vbuf = gpu::create_buffer(gpu_dev, disc.data(),
                                         disc.size() * sizeof(float), gpu::Usage::Vertex);
        gpu::VertexAttr attrs[] = {{ 0, gpu::VertexFormat::F32x2, 0, 0 }};
        gpu::VertexSlot slots[] = {{ 2 * sizeof(float) }};
        gpu::BindEntry binds[] = {{ 63, gpu::Bind::Uniform, sizeof(ShadowParamsGPU) }};
        gpu::RenderPipelineDesc d;
        d.shaders.wgsl = cursor_shadow_wgsl_src;
        d.shaders.vert_glsl = cursor_shadow_vert_src;
        d.shaders.frag_glsl = cursor_shadow_frag_src;
        d.attrs = attrs; d.attr_count = 1;
        d.slots = slots; d.slot_count = 1;
        d.binds = binds; d.bind_count = 1;
        d.topology = gpu::Topology::Triangles;
        d.depth_test = false; d.depth_write = true; d.blend = true;
        shadow_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!shadow_pipeline.handle) std::fprintf(stderr, "[renderer] shadow pipeline failed\n");
        else std::printf("[renderer] shadow pipeline compiled (gpu:: seam)\n");
        shadow_ubo = gpu::create_buffer(gpu_dev, nullptr, sizeof(ShadowParamsGPU), gpu::Usage::Uniform);
    }
    {
        // Crosshair — fixed centre X (8 line verts, screen-space offsets).
        const float gap = 3.0f, arm = 8.0f;
        float xh[] = {
            -arm, -arm,  -gap, -gap,
             gap,  gap,   arm,  arm,
             arm, -arm,   gap, -gap,
            -gap,  gap,  -arm,  arm,
        };
        crosshair_vbuf = gpu::create_buffer(gpu_dev, xh, sizeof(xh), gpu::Usage::Vertex);
        gpu::VertexAttr attrs[] = {{ 0, gpu::VertexFormat::F32x2, 0, 0 }};
        gpu::VertexSlot slots[] = {{ 2 * sizeof(float) }};
        gpu::BindEntry binds[] = {{ 63, gpu::Bind::Uniform, sizeof(CrosshairParamsGPU) }};
        gpu::RenderPipelineDesc d;
        d.shaders.wgsl = crosshair_wgsl_src;
        d.shaders.vert_glsl = crosshair_vert_src;
        d.shaders.frag_glsl = crosshair_frag_src;
        d.attrs = attrs; d.attr_count = 1;
        d.slots = slots; d.slot_count = 1;
        d.binds = binds; d.bind_count = 1;
        d.topology = gpu::Topology::Lines;
        d.depth_test = false; d.depth_write = true; d.blend = true;
        crosshair_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!crosshair_pipeline.handle) std::fprintf(stderr, "[renderer] crosshair pipeline failed\n");
        else std::printf("[renderer] crosshair pipeline compiled (gpu:: seam)\n");
        crosshair_ubo = gpu::create_buffer(gpu_dev, nullptr, sizeof(CrosshairParamsGPU), gpu::Usage::Uniform);
    }

    // Screen-buffer MRT pipeline — on the gpu:: seam. No vertex buffers: the vertex
    // stage reads the working mesh's index list, positions and normals from storage
    // (bindings 10-12) + a view/proj UBO; writes all four MRT attachments. The
    // offscreen target itself is created lazily (window size).
    {
        gpu::BindEntry binds[] = {
            { 63, gpu::Bind::Uniform, sizeof(ScreenParamsGPU) },
            { 10, gpu::Bind::StorageRead, 0 }, { 11, gpu::Bind::StorageRead, 0 },
            { 12, gpu::Bind::StorageRead, 0 },
        };
        gpu::RenderPipelineDesc d;
        d.shaders.wgsl = screen_buf_wgsl_src;
        d.shaders.vert_glsl = screen_buf_vert_src;
        d.shaders.frag_glsl = screen_buf_frag_src;
        d.binds = binds; d.bind_count = 4;
        d.topology = gpu::Topology::Triangles;
        d.depth_test = true; d.depth_write = true; d.blend = false;
        // Offscreen MRT signature: writes all four attachments of the screen target.
        static const gpu::TexFormat screen_targets[] = {
            gpu::TexFormat::R32F, gpu::TexFormat::RGB16F,
            gpu::TexFormat::R32UI, gpu::TexFormat::RG16F };
        d.color_targets = screen_targets; d.color_target_count = 4;
        screen_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!screen_pipeline.handle) std::fprintf(stderr, "[renderer] screen pipeline failed\n");
        else std::printf("[renderer] screen pipeline compiled (gpu:: seam)\n");
        screen_ubo = gpu::create_buffer(gpu_dev, nullptr, sizeof(ScreenParamsGPU), gpu::Usage::Uniform);
    }

    // Debug wireframe overlay — on the gpu:: seam. Screen-space fat lines: a
    // Triangles pipeline with NO vertex buffers — the vertex stage pulls edge
    // endpoints from the mesh position SSBO (binding 0) through the edge-pair
    // SSBO (binding 1, built lazily in draw_debug_mesh) and expands each edge
    // into an antialiased ribbon (see debug_vert_src). depth_write off: the
    // feathered fringes must not occlude neighbouring lines' blends.
    {
        gpu::BindEntry binds[] = {
            { 0,  gpu::Bind::StorageRead, 0 },
            { 1,  gpu::Bind::StorageRead, 0 },
            { 63, gpu::Bind::Uniform, sizeof(DebugParamsGPU) },
        };
        gpu::RenderPipelineDesc d;
        d.shaders.wgsl = debug_wgsl_src;
        d.shaders.vert_glsl = debug_vert_src;
        d.shaders.frag_glsl = debug_edge_frag_src;
        d.binds = binds; d.bind_count = 3;
        d.topology = gpu::Topology::Triangles;
        d.depth_test = true; d.depth_write = false; d.blend = true;
        debug_edge_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!debug_edge_pipeline.handle) std::fprintf(stderr, "[renderer] debug edge pipeline failed\n");
        else std::printf("[renderer] debug edge pipeline compiled (gpu:: seam)\n");
        debug_edge_ubo = gpu::create_buffer(gpu_dev, nullptr, sizeof(DebugParamsGPU), gpu::Usage::Uniform);
    }
    // debug_edge_vbo (edge index buffer) is created lazily in draw_debug_mesh.
    // Overlay wire + fills (flush_overlay): the same ribbon, per-segment colour and width.
    // Lines: one pipeline depth-tested, one not (the "behind the sculpt" x-ray); fills
    // depth-tested. None writes depth: overlays never hide each other.
    {
        gpu::BindEntry binds[] = {
            { 0,  gpu::Bind::StorageRead, 0 },
            { 63, gpu::Bind::Uniform, sizeof(DebugParamsGPU) },
        };
        gpu::RenderPipelineDesc d;
        d.shaders.wgsl = ov_line_wgsl_src;
        d.shaders.vert_glsl = ov_line_vert_src;
        d.shaders.frag_glsl = ov_line_frag_src;
        d.binds = binds; d.bind_count = 2;
        d.topology = gpu::Topology::Triangles;
        d.depth_test = true; d.depth_write = false; d.blend = true;
        ov_line_depth = gpu::create_render_pipeline(gpu_dev, d);
        d.depth_test = false;
        ov_line_xray = gpu::create_render_pipeline(gpu_dev, d);
        d.shaders.wgsl = ov_tri_wgsl_src;
        d.shaders.vert_glsl = ov_tri_vert_src;
        d.shaders.frag_glsl = ov_tri_frag_src;
        d.depth_test = true;
        ov_tri_pipeline = gpu::create_render_pipeline(gpu_dev, d);
        if (!ov_line_depth.handle || !ov_line_xray.handle || !ov_tri_pipeline.handle)
            std::fprintf(stderr, "[renderer] overlay pipelines failed\n");
        else std::printf("[renderer] overlay pipelines compiled (gpu:: seam)\n");
        ov_ubo = gpu::create_buffer(gpu_dev, nullptr, sizeof(DebugParamsGPU), gpu::Usage::Uniform);
    }

    initialized = true;
}

void Renderer::upload_mesh(const Mesh& mesh) {
    uint32_t vc = mesh.vertex_count();

    // Any full re-upload may carry new topology (remesh, merge, multires level,
    // valence flips) — invalidate the wireframe overlay's cached edge buffer so
    // it rebuilds against the new indices even when the tri count is unchanged.
    invalidate_debug_mesh();

    // Consume the one-shot GPU geometry source (set only between a GPU cascade
    // replay and the sync that follows it). Sizes re-checked here: a mismatch
    // means the source is not this mesh — fall back to the CPU path.
    GeometrySource src = geom_src;
    geom_src = GeometrySource{};
    const uint64_t pn_bytes  = (uint64_t)vc * 3 * sizeof(float);
    const uint64_t ebo_bytes = (uint64_t)mesh.indices.size() * sizeof(uint32_t);
    const bool gpu_geom = src.valid
        && src.vcount == vc && src.index_count == (uint32_t)mesh.indices.size()
        && src.pos  && src.pos->handle  && src.pos->size  >= pn_bytes
        && src.norm && src.norm->handle && src.norm->size >= pn_bytes
        && src.ebo  && src.ebo->handle  && src.ebo->size  == ebo_bytes;

    // Positions/normals/mask stream through upload_soa3/upload_mask below (positions and
    // normals skipped when they arrive by GPU copy). The paint composite fills a whole
    // buffer in one call, so colour + active layer keep full-size temps (8 B/vert).
    std::vector<uint32_t> col_buf(vc), layer_buf(vc);
    for (uint32_t i = 0; i < vc; i++) layer_buf[i] = paint_layer_px(mesh, i);
    paint_composite(mesh.paint_layers, mesh.color, vc, col_buf.data());
    color_writes++;

    // pos/norm/ebo + mask/color: owned seam buffers. pos/norm carry Vertex|Storage,
    // ebo Index|Storage, mask/color Vertex|Storage (vertex attribute + brush-written
    // storage). The renderer's own `vao` is unused at draw (the seam render pipeline
    // owns the draw-time VAO), so no vertex-attribute pointers are configured here.
    // A size change releases+recreates (new handle) → Scene::bind_active_ refreshes the
    // compute.mask_ssbo / color_ssbo aliases right after this call.
    if (gpu_geom) {
        // Residency dedupe: the working geometry is already in VRAM (cascade
        // replay output) — allocate-on-size-change like ensure_buffer, then
        // device-local copies instead of dragging ~V*24B + T*12B across the bus.
        if (!vbo_pos.handle || vbo_pos.size != pn_bytes) {
            gpu::release_buffer(vbo_pos);
            vbo_pos = gpu::create_buffer(gpu_dev, nullptr, pn_bytes,
                                         gpu::Usage::Vertex | gpu::Usage::Storage);
        }
        if (!vbo_norm.handle || vbo_norm.size != pn_bytes) {
            gpu::release_buffer(vbo_norm);
            vbo_norm = gpu::create_buffer(gpu_dev, nullptr, pn_bytes,
                                          gpu::Usage::Vertex | gpu::Usage::Storage);
        }
        if (!ebo.handle || ebo.size != ebo_bytes) {
            gpu::release_buffer(ebo);
            ebo = gpu::create_buffer(gpu_dev, nullptr, ebo_bytes,
                                     gpu::Usage::Index | gpu::Usage::Storage);
        }
        gpu::copy_buffer(gpu_dev, *src.pos,  0, vbo_pos,  0, pn_bytes);
        gpu::copy_buffer(gpu_dev, *src.norm, 0, vbo_norm, 0, pn_bytes);
        gpu::copy_buffer(gpu_dev, *src.ebo,  0, ebo,      0, ebo_bytes);
        std::printf("[residency] display pos/norm/ebo via gpu copy (%u verts)\n", vc);
    } else {
        upload_soa3(gpu_dev, vbo_pos, mesh.pos_x, mesh.pos_y, mesh.pos_z, vc,
                    gpu::Usage::Vertex | gpu::Usage::Storage);
        upload_soa3(gpu_dev, vbo_norm, mesh.norm_x, mesh.norm_y, mesh.norm_z, vc,
                    gpu::Usage::Vertex | gpu::Usage::Storage);
        ensure_buffer(gpu_dev, ebo, mesh.indices.data(), ebo_bytes,
                      gpu::Usage::Index | gpu::Usage::Storage);
    }
    upload_mask(gpu_dev, vbo_mask, mesh.mask, vc, gpu::Usage::Vertex | gpu::Usage::Storage);
    ensure_buffer(gpu_dev, vbo_color, col_buf.data(), (uint64_t)col_buf.size()*sizeof(uint32_t),
                  gpu::Usage::Vertex | gpu::Usage::Storage);
    ensure_buffer(gpu_dev, ssbo_paint_layer, layer_buf.data(),
                  (uint64_t)layer_buf.size()*sizeof(uint32_t), gpu::Usage::Storage);

    // Density field rides the same lifecycle as mask/color (compute.density_ssbo
    // aliases it); unpainted verts default to the neutral 0.5.
    std::vector<float> dens_buf(vc);
    for (uint32_t i = 0; i < vc; i++)
        dens_buf[i] = (i < mesh.density.size()) ? mesh.density[i] : 0.5f;
    ensure_buffer(gpu_dev, vbo_density, dens_buf.data(), (uint64_t)dens_buf.size()*sizeof(float),
                  gpu::Usage::Vertex | gpu::Usage::Storage);
    upload_textured(active_textured, mesh);
}

bool Renderer::grow_working(uint32_t vc, uint32_t tc, uint32_t keep_vc, uint32_t keep_tc) {
    bool grew = false;
    auto grow = [&](gpu::Buffer& b, uint32_t rows, uint32_t keep, uint64_t row_bytes, gpu::Usage usage) {
        if (b.handle && b.size >= rows * row_bytes) return;
        const uint64_t room = (uint64_t)gpu::grown_rows(rows, (uint32_t)(b.size / row_bytes), row_bytes) * row_bytes;
        gpu::grow_buffer(gpu_dev, b, room, keep * row_bytes, usage);
        grew = true;
    };
    const gpu::Usage vert = gpu::Usage::Vertex | gpu::Usage::Storage;
    grow(vbo_pos,          vc, keep_vc, 12, vert);
    grow(vbo_norm,         vc, keep_vc, 12, vert);
    grow(vbo_mask,         vc, keep_vc, 4,  vert);
    grow(vbo_color,        vc, keep_vc, 4,  vert);
    grow(vbo_density,      vc, keep_vc, 4,  vert);
    grow(ssbo_paint_layer, vc, keep_vc, 4,  gpu::Usage::Storage);
    grow(ebo,              tc, keep_tc, 12, gpu::Usage::Index | gpu::Usage::Storage);
    return grew;
}

void Renderer::update_mask(const Mesh& mesh) {
    uint32_t vc = mesh.vertex_count();
    std::vector<float> mask_buf(vc);
    for (uint32_t i = 0; i < vc; i++)
        mask_buf[i] = (i < mesh.mask.size()) ? mesh.mask[i] : 0.0f;
    gpu::write_buffer(gpu_dev, vbo_mask, 0, mask_buf.data(), (uint64_t)vc * sizeof(float));
}

void Renderer::update_mask_partial(const Mesh& mesh, const std::vector<uint32_t>& dirty_verts) {
    if (dirty_verts.empty()) return;

    uint32_t min_idx = dirty_verts[0], max_idx = dirty_verts[0];
    for (uint32_t v : dirty_verts) {
        if (v < min_idx) min_idx = v;
        if (v > max_idx) max_idx = v;
    }

    uint32_t range = max_idx - min_idx + 1;
    std::vector<float> buf(range);
    for (uint32_t i = 0; i < range; i++) {
        uint32_t v = min_idx + i;
        buf[i] = (v < mesh.mask.size()) ? mesh.mask[v] : 0.0f;
    }

    gpu::write_buffer(gpu_dev, vbo_mask, (uint64_t)min_idx * sizeof(float),
                      buf.data(), (uint64_t)range * sizeof(float));
}

void Renderer::update_mesh_partial(const Mesh& mesh, const std::vector<uint32_t>& dirty_verts) {
    if (dirty_verts.empty()) return;

    uint32_t min_idx = dirty_verts[0], max_idx = dirty_verts[0];
    for (uint32_t v : dirty_verts) {
        if (v < min_idx) min_idx = v;
        if (v > max_idx) max_idx = v;
    }

    uint32_t range = max_idx - min_idx + 1;
    std::vector<float> pos(range * 3), norm(range * 3);
    for (uint32_t i = 0; i < range; i++) {
        uint32_t v = min_idx + i;
        pos[i*3+0] = mesh.pos_x[v]; pos[i*3+1] = mesh.pos_y[v]; pos[i*3+2] = mesh.pos_z[v];
        norm[i*3+0] = mesh.norm_x[v]; norm[i*3+1] = mesh.norm_y[v]; norm[i*3+2] = mesh.norm_z[v];
    }

    uint32_t offset = min_idx * 3 * sizeof(float);
    uint32_t size = range * 3 * sizeof(float);

    gpu::write_buffer(gpu_dev, vbo_pos,  offset, pos.data(),  size);
    gpu::write_buffer(gpu_dev, vbo_norm, offset, norm.data(), size);
}

void Renderer::update_mesh_verts(const Mesh& mesh, const std::vector<uint32_t>& verts) {
    if (verts.empty()) return;

    static std::vector<uint32_t> sorted;
    sorted = verts;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());

    static std::vector<float> pos, norm;
    size_t i = 0, n = sorted.size();
    while (i < n) {
        // Coalesce a maximal run of consecutive vertex indices. Verts NOT in the
        // list are never included (runs hold no gaps), so untouched geometry —
        // and its GPU normals — is left exactly as the compute brush left it.
        uint32_t start = sorted[i], end = start;
        size_t j = i + 1;
        while (j < n && sorted[j] == end + 1) { end = sorted[j]; ++j; }
        uint32_t run = end - start + 1;

        pos.resize(run * 3);
        norm.resize(run * 3);
        for (uint32_t k = 0; k < run; k++) {
            uint32_t v = start + k;
            pos[k*3+0] = mesh.pos_x[v]; pos[k*3+1] = mesh.pos_y[v]; pos[k*3+2] = mesh.pos_z[v];
            norm[k*3+0] = mesh.norm_x[v]; norm[k*3+1] = mesh.norm_y[v]; norm[k*3+2] = mesh.norm_z[v];
        }
        uint32_t off = start * 3 * sizeof(float);
        uint32_t sz  = run * 3 * sizeof(float);
        gpu::write_buffer(gpu_dev, vbo_pos,  off, pos.data(),  sz);
        gpu::write_buffer(gpu_dev, vbo_norm, off, norm.data(), sz);
        i = j;
    }
}

void Renderer::update_mask_verts(const Mesh& mesh, const std::vector<uint32_t>& verts) {
    if (verts.empty()) return;

    static std::vector<uint32_t> sorted;
    sorted = verts;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());

    // The working VBO is sized for the current level; ids past vertex_count are
    // stale (another level's) and on WebGPU an OOB writeBuffer can kill the device.
    const uint32_t vc = mesh.vertex_count();
    if (sorted.back() >= vc) {
        size_t keep = std::lower_bound(sorted.begin(), sorted.end(), vc) - sorted.begin();
        std::printf("[paint-audit] mask upload CLAMP: %zu/%zu ids >= vcount %u (max %u)\n",
                    sorted.size() - keep, sorted.size(), vc, sorted.back());
        sorted.resize(keep);
        if (sorted.empty()) return;
    }

    static std::vector<float> buf;
    size_t i = 0, n = sorted.size();
    while (i < n) {
        uint32_t start = sorted[i], end = start;
        size_t j = i + 1;
        while (j < n && sorted[j] == end + 1) { end = sorted[j]; ++j; }
        uint32_t run = end - start + 1;

        buf.resize(run);
        for (uint32_t k = 0; k < run; k++) {
            uint32_t v = start + k;
            buf[k] = (v < mesh.mask.size()) ? mesh.mask[v] : 0.0f;
        }
        gpu::write_buffer(gpu_dev, vbo_mask, (uint64_t)start * sizeof(float),
                          buf.data(), (uint64_t)run * sizeof(float));
        i = j;
    }
}

// Density field uploaders, mirror of the mask pair. Missing entries default to
// the neutral 0.5 (unpainted = uniform remesh).
void Renderer::update_density(const Mesh& mesh) {
    uint32_t vc = mesh.vertex_count();
    std::vector<float> buf(vc);
    for (uint32_t i = 0; i < vc; i++)
        buf[i] = (i < mesh.density.size()) ? mesh.density[i] : 0.5f;
    gpu::write_buffer(gpu_dev, vbo_density, 0, buf.data(), (uint64_t)vc * sizeof(float));
}

void Renderer::update_density_verts(const Mesh& mesh, const std::vector<uint32_t>& verts) {
    if (verts.empty()) return;
    std::vector<uint32_t> sorted = verts;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());

    // Same OOB clamp as the mask/color uploaders: ids past the current level's
    // vertex count are stale, and an OOB writeBuffer can kill a WebGPU device.
    const uint32_t vc = mesh.vertex_count();
    if (sorted.back() >= vc) {
        size_t keep = std::lower_bound(sorted.begin(), sorted.end(), vc) - sorted.begin();
        std::printf("[paint-audit] density upload CLAMP: %zu/%zu ids >= vcount %u (max %u)\n",
                    sorted.size() - keep, sorted.size(), vc, sorted.back());
        sorted.resize(keep);
        if (sorted.empty()) return;
    }

    static std::vector<float> buf;
    size_t i = 0, n = sorted.size();
    while (i < n) {
        uint32_t start = sorted[i], end = start;
        size_t j = i + 1;
        while (j < n && sorted[j] == end + 1) { end = sorted[j]; ++j; }
        uint32_t run = end - start + 1;

        buf.resize(run);
        for (uint32_t k = 0; k < run; k++) {
            uint32_t v = start + k;
            buf[k] = (v < mesh.density.size()) ? mesh.density[v] : 0.5f;
        }
        gpu::write_buffer(gpu_dev, vbo_density, (uint64_t)start * sizeof(float),
                          buf.data(), (uint64_t)run * sizeof(float));
        i = j;
    }
}

// Packed RGBA8 color, mirror of the mask uploaders. Missing entries default to
// white (0xFFFFFFFF) so an unpainted vertex renders byte-identical to today.
void Renderer::update_color(const Mesh& mesh) {
    color_writes++;
    uint32_t vc = mesh.vertex_count();
    std::vector<uint32_t> buf(vc);
    for (uint32_t i = 0; i < vc; i++) buf[i] = paint_layer_px(mesh, i);
    gpu::write_buffer(gpu_dev, ssbo_paint_layer, 0, buf.data(), (uint64_t)vc * sizeof(uint32_t));
    paint_composite(mesh.paint_layers, mesh.color, vc, buf.data());
    gpu::write_buffer(gpu_dev, vbo_color, 0, buf.data(), (uint64_t)vc * sizeof(uint32_t));
}

void Renderer::update_color_pose(const Mesh& mesh, const PoseBinding& bind, bool show_paint, float show) {
    const uint32_t vc = mesh.vertex_count();
    std::vector<uint32_t> buf(vc, 0xFFFFFFFFu);
    if (show_paint) paint_composite(mesh.paint_layers, mesh.color, vc, buf.data());
    for (size_t i = 0; i < bind.ids.size(); i++) {
        const uint32_t v = bind.ids[i];
        if (v < vc) buf[v] = pose_weight_color(pose_weight(&bind.w[i * 8]), buf[v], show);
    }
    gpu::write_buffer(gpu_dev, vbo_color, 0, buf.data(), (uint64_t)vc * sizeof(uint32_t));
}

void Renderer::update_color_partial(const Mesh& mesh, const std::vector<uint32_t>& dirty_verts) {
    if (dirty_verts.empty()) return;
    color_writes++;

    uint32_t min_idx = dirty_verts[0], max_idx = dirty_verts[0];
    for (uint32_t v : dirty_verts) {
        if (v < min_idx) min_idx = v;
        if (v > max_idx) max_idx = v;
    }

    uint32_t range = max_idx - min_idx + 1;
    std::vector<uint32_t> buf(range);
    for (uint32_t i = 0; i < range; i++) buf[i] = paint_layer_px(mesh, min_idx + i);
    gpu::write_buffer(gpu_dev, ssbo_paint_layer, (uint64_t)min_idx * sizeof(uint32_t),
                      buf.data(), (uint64_t)range * sizeof(uint32_t));
    for (uint32_t i = 0; i < range; i++)
        buf[i] = paint_composite_vertex(mesh.paint_layers, mesh.color, min_idx + i);
    gpu::write_buffer(gpu_dev, vbo_color, (uint64_t)min_idx * sizeof(uint32_t),
                      buf.data(), (uint64_t)range * sizeof(uint32_t));
}

void Renderer::update_color_verts(const Mesh& mesh, const std::vector<uint32_t>& verts) {
    if (verts.empty()) return;
    color_writes++;

    static std::vector<uint32_t> sorted;
    sorted = verts;
    std::sort(sorted.begin(), sorted.end());
    sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());

    // Same OOB guard as update_mask_verts — stale ids must not reach writeBuffer.
    const uint32_t vc = mesh.vertex_count();
    if (sorted.back() >= vc) {
        size_t keep = std::lower_bound(sorted.begin(), sorted.end(), vc) - sorted.begin();
        std::printf("[paint-audit] color upload CLAMP: %zu/%zu ids >= vcount %u (max %u)\n",
                    sorted.size() - keep, sorted.size(), vc, sorted.back());
        sorted.resize(keep);
        if (sorted.empty()) return;
    }

    static std::vector<uint32_t> buf;
    size_t i = 0, n = sorted.size();
    while (i < n) {
        uint32_t start = sorted[i], end = start;
        size_t j = i + 1;
        while (j < n && sorted[j] == end + 1) { end = sorted[j]; ++j; }
        uint32_t run = end - start + 1;

        buf.resize(run);
        for (uint32_t k = 0; k < run; k++) buf[k] = paint_layer_px(mesh, start + k);
        gpu::write_buffer(gpu_dev, ssbo_paint_layer, (uint64_t)start * sizeof(uint32_t),
                          buf.data(), (uint64_t)run * sizeof(uint32_t));
        for (uint32_t k = 0; k < run; k++)
            buf[k] = paint_composite_vertex(mesh.paint_layers, mesh.color, start + k);
        gpu::write_buffer(gpu_dev, vbo_color, (uint64_t)start * sizeof(uint32_t),
                          buf.data(), (uint64_t)run * sizeof(uint32_t));
        i = j;
    }
}

void Renderer::draw_background(int w, int h) {
    gpu::RenderTarget target;
    target.width = w; target.height = h;
#if defined(CHISEL_BACKEND_WEBGPU)
    // First default-framebuffer pass of the frame: it owns the colour+depth clear
    // via loadOp=Clear (there is no separate glClear on webgpu — see backend
    // begin_render_pass, which keys both colour and depth loadOp off t.clear).
    // The gradient quad covers every pixel so the colour clear value is moot; the
    // point is the depth clear to 1.0. GL keeps its own explicit clear in main.
    target.clear = true;
#endif
    gpu::RenderPass rp = gpu::begin_render_pass(gpu_dev, target);
    gpu::set_pipeline(rp, bg_pipeline);
    gpu::set_vertex_buffer(rp, 0, bg_vbuf);
    gpu::draw(rp, 4);
    gpu::end_render_pass(rp);
}

// Fill + upload the matcap Params UBO from the camera and per-draw flags. Shared
// by draw_mesh (active entity) and draw_display (inactive entities).
void Renderer::upload_matcap_params(const Camera& cam, int w, int h, bool selected) {
    MatcapParamsGPU p;
    cam.get_view_matrix(p.view);
    cam.get_projection_matrix(p.proj, (float)w / (float)h);
    // The user-adjustable facing threshold was removed on 2026-08-07 ([ / ] became
    // brush size). The field stays in the UBO — and its silhouette-band branch stays
    // in both shaders — so the std140 block keeps its layout; 0 is the value the
    // knob shipped with and the branch is inert there.
    p.facing_threshold = 0.0f;
    p.obj_mask = (selected ? 0.0f : 1.0f) + (cut_look ? 2.0f : 0.0f);
    p.paint_visible = paint_visible;
    p.matcap_contrast = matcap_contrast;
    p.flat_shading = flat_shading;
    for (int i = 0; i < 3; i++) p.obj_tint[i] = unselected_tint[i];
    gpu::write_buffer(gpu_dev, matcap_ubo, 0, &p, sizeof p);
}

void Renderer::draw_mesh(const Camera& cam, int w, int h, uint32_t index_count,
                          bool selected, float tex_mix) {
    if (!cut_look && draw_textured(cam, w, h, active_textured, ebo, vbo_pos, vbo_norm, vbo_mask, vbo_color,
                      index_count, selected, tex_mix))
        return;
    upload_matcap_params(cam, w, h, selected);
    gpu::RenderPipeline& pipe = cut_look ? matcap_ghost_pipeline : matcap_pipeline;

    gpu::RenderTarget target; target.width = w; target.height = h;
    gpu::RenderPass rp = gpu::begin_render_pass(gpu_dev, target);
    gpu::set_pipeline(rp, pipe);
    gpu::BindBufferEntry be[] = {{ 63, &matcap_ubo, sizeof(MatcapParamsGPU) }};
    gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, pipe, be, 1);
    gpu::set_bind_group(rp, pipe, grp);
    gpu::set_vertex_buffer(rp, 0, vbo_pos);
    gpu::set_vertex_buffer(rp, 1, vbo_norm);
    gpu::set_vertex_buffer(rp, 2, vbo_mask);
    gpu::set_vertex_buffer(rp, 3, vbo_color);
    gpu::set_index_buffer(rp, ebo);
    gpu::draw_indexed_sliced(rp, index_count);
    gpu::end_render_pass(rp);
    gpu::release_bind_group(grp);
}

// ---- Per-entity static display buffers ----

void Renderer::upload_display(EntityGpu& g, const Mesh& mesh) {
    uint32_t vc = mesh.vertex_count();
    g.bound_ok = g.box_ok = false;   // the surface may have moved: the group hop re-measures it

    std::vector<uint32_t> col_buf(vc);
    paint_composite(mesh.paint_layers, mesh.color, vc, col_buf.data());   // display only

    // Display-only buffers: vertex attributes for the matcap + pick draws (pos also
    // bound as a pick vertex buffer). The render pipeline owns the vertex layout.
    // Storage too: the textured draw reads all five by index instead of as attributes.
    const gpu::Usage vs = gpu::Usage::Vertex | gpu::Usage::Storage;
    upload_soa3(gpu_dev, g.vbo_pos, mesh.pos_x, mesh.pos_y, mesh.pos_z, vc, vs);
    upload_soa3(gpu_dev, g.vbo_norm, mesh.norm_x, mesh.norm_y, mesh.norm_z, vc, vs);
    upload_mask(gpu_dev, g.vbo_mask, mesh.mask, vc, vs);
    ensure_buffer(gpu_dev, g.vbo_color, col_buf.data(), (uint64_t)col_buf.size()*sizeof(uint32_t), vs);
    ensure_buffer(gpu_dev, g.ebo, mesh.indices.data(),
                  (uint64_t)mesh.indices.size()*sizeof(uint32_t), gpu::Usage::Index | gpu::Usage::Storage);
    upload_textured(g.textured, mesh);

    g.index_count = (uint32_t)mesh.indices.size();
    g.dirty = false;
}

void Renderer::free_display(EntityGpu& g) {
    gpu::release_buffer(g.vbo_pos);
    gpu::release_buffer(g.vbo_norm);
    gpu::release_buffer(g.vbo_mask);
    gpu::release_buffer(g.vbo_color);
    gpu::release_buffer(g.ebo);
    free_textured(g.textured);
    g = EntityGpu();
}

void Renderer::draw_display(const Camera& cam, EntityGpu& g, int w, int h, bool selected,
                            float tex_mix) {
    if (g.index_count == 0) return;
    if (!cut_look && draw_textured(cam, w, h, g.textured, g.ebo, g.vbo_pos, g.vbo_norm, g.vbo_mask, g.vbo_color,
                      g.index_count, selected, tex_mix))
        return;
    upload_matcap_params(cam, w, h, selected);
    gpu::RenderPipeline& pipe = cut_look ? matcap_ghost_pipeline : matcap_pipeline;

    gpu::RenderTarget target; target.width = w; target.height = h;
    gpu::RenderPass rp = gpu::begin_render_pass(gpu_dev, target);
    gpu::set_pipeline(rp, pipe);
    gpu::BindBufferEntry be[] = {{ 63, &matcap_ubo, sizeof(MatcapParamsGPU) }};
    gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, pipe, be, 1);
    gpu::set_bind_group(rp, pipe, grp);
    gpu::set_vertex_buffer(rp, 0, g.vbo_pos);
    gpu::set_vertex_buffer(rp, 1, g.vbo_norm);
    gpu::set_vertex_buffer(rp, 2, g.vbo_mask);
    gpu::set_vertex_buffer(rp, 3, g.vbo_color);
    gpu::set_index_buffer(rp, g.ebo);
    gpu::draw_indexed_sliced(rp, g.index_count);
    gpu::end_render_pass(rp);
    gpu::release_bind_group(grp);
}

// ---- Copies (part_source.h) ----

void Renderer::upload_copies(PartSource::Batch& b, const std::vector<CopyGpu>& now) {
    const size_t bytes = now.size() * sizeof(CopyGpu);
    if (b.buf.handle && now.size() == b.now.size()
        && (bytes == 0 || std::memcmp(now.data(), b.now.data(), bytes) == 0)) return;
    b.now = now;
    if (bytes) ensure_buffer(gpu_dev, b.buf, now.data(), bytes, gpu::Usage::Vertex);
}

void Renderer::free_part(PartSource& s) {
    free_display(s.gpu);
    for (PartSource::Batch* b : {&s.solid, &s.ghost}) {
        gpu::release_buffer(b->buf);
        b->now.clear();
    }
}

void Renderer::draw_copies(const Camera& cam, PartSource& s, int w, int h, bool ghosts) {
    PartSource::Batch& b = ghosts ? s.ghost : s.solid;
    gpu::RenderPipeline& pipe = ghosts ? matcap_inst_ghost_pipeline : matcap_inst_pipeline;
    if (b.now.empty() || s.gpu.index_count == 0 || !pipe.handle) return;
    upload_matcap_params(cam, w, h, true);   // the look comes with each copy

    gpu::RenderTarget target; target.width = w; target.height = h;
    gpu::RenderPass rp = gpu::begin_render_pass(gpu_dev, target);
    gpu::set_pipeline(rp, pipe);
    gpu::BindBufferEntry be[] = {{ 63, &matcap_ubo, sizeof(MatcapParamsGPU) }};
    gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, pipe, be, 1);
    gpu::set_bind_group(rp, pipe, grp);
    gpu::set_vertex_buffer(rp, 0, s.gpu.vbo_pos);
    gpu::set_vertex_buffer(rp, 1, s.gpu.vbo_norm);
    gpu::set_vertex_buffer(rp, 2, s.gpu.vbo_mask);
    gpu::set_vertex_buffer(rp, 3, s.gpu.vbo_color);
    gpu::set_vertex_buffer(rp, 4, b.buf);
    gpu::set_index_buffer(rp, s.gpu.ebo);
    gpu::draw_indexed_instanced(rp, s.gpu.index_count, (uint32_t)b.now.size());
    gpu::end_render_pass(rp);
    gpu::release_bind_group(grp);
}

// ---- Textured sculpt ----

void Renderer::upload_textured(TexturedGpu& t, const Mesh& mesh) {
    const uint64_t uv_bytes = (uint64_t)mesh.uv.size() * sizeof(float);
    // Past the device's storage binding limit (a textured import subdivided a few
    // levels up) it shows untextured rather than not at all.
    if (!mesh.texture || !mesh.has_uv() || mesh.texture->w <= 0 || !textured_pipeline.handle
        || uv_bytes > gpu::device_limits().max_storage_binding_size
        || (uint64_t)mesh.indices.size() * 4 > gpu::device_limits().max_storage_binding_size) {
        if (t.corners && mesh.texture)
            std::printf("[renderer] textured draw off: %llu MB of UVs is past the binding limit\n",
                        (unsigned long long)(uv_bytes >> 20));
        free_textured(t);
        return;
    }
    ensure_buffer(gpu_dev, t.uv, mesh.uv.data(), uv_bytes, gpu::Usage::Storage);
    if (t.src != mesh.texture) {
        gpu::release_texture(t.tex);
        t.tex = gpu::create_sampled_texture(gpu_dev, mesh.texture->w, mesh.texture->h,
                                            mesh.texture->rgba.data(), true);
        t.src = mesh.texture;
    }
    if (!t.normal_made || t.normal_src != mesh.normal_map) {
        static const uint8_t flat[4] = {128, 128, 255, 255};
        gpu::release_texture(t.normal);
        t.normal = mesh.normal_map
            ? gpu::create_sampled_texture(gpu_dev, mesh.normal_map->w, mesh.normal_map->h, mesh.normal_map->rgba.data(), true)
            : gpu::create_sampled_texture(gpu_dev, 1, 1, flat, true);
        t.normal_src = mesh.normal_map;
        t.normal_made = true;
    }
    t.corners = (uint32_t)mesh.indices.size();
}

void Renderer::free_textured(TexturedGpu& t) {
    gpu::release_buffer(t.uv);
    gpu::release_texture(t.tex);
    gpu::release_texture(t.normal);
    t = TexturedGpu();
}

bool Renderer::draw_textured(const Camera& cam, int w, int h, TexturedGpu& t, const gpu::Buffer& idx,
                             const gpu::Buffer& pos, const gpu::Buffer& nrm, const gpu::Buffer& mask,
                             const gpu::Buffer& col, uint32_t index_count, bool selected,
                             float tex_mix) {
    // A hidden texture is the plain draw exactly, and that one is cheaper.
    if (!t.corners || t.corners != index_count || !textured_pipeline.handle || tex_mix <= 0.0f)
        return false;
    upload_matcap_params(cam, w, h, selected);
    const float mixv[4] = {tex_mix, t.normal_src ? 1.0f : 0.0f, 0.0f, 0.0f};
    gpu::write_buffer(gpu_dev, textured_ubo, 0, mixv, sizeof mixv);
    gpu::RenderTarget target; target.width = w; target.height = h;
    gpu::RenderPass rp = gpu::begin_render_pass(gpu_dev, target);
    gpu::set_pipeline(rp, textured_pipeline);
    gpu::BindBufferEntry be[] = {
        { 63, &matcap_ubo, sizeof(MatcapParamsGPU) }, { 62, &textured_ubo, 16 },
        { 10, &idx, 0 }, { 11, &pos, 0 }, { 12, &nrm, 0 },
        { 13, &mask, 0 }, { 14, &col, 0 }, { 15, &t.uv, 0 },
    };
    gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, textured_pipeline, be, 8, &t.tex, &t.normal);
    gpu::set_bind_group(rp, textured_pipeline, grp);
    gpu::draw_sliced(rp, index_count);
    gpu::end_render_pass(rp);
    gpu::release_bind_group(grp);
    return true;
}

// ---- Bake preview ----

void Renderer::upload_baked(uint32_t serial, const float* pos, const float* nrm, const float* tan,
                            const float* uv, uint32_t corners, int res,
                            const uint8_t* color_rgba, const uint8_t* normal_rgba) {
    if (serial == baked_serial && baked_corners == corners) return;
    baked_serial = serial;
    baked_corners = corners;
    if (!corners) return;
    ensure_buffer(gpu_dev, baked_pos, pos, (uint64_t)corners * 3 * sizeof(float), gpu::Usage::Vertex);
    ensure_buffer(gpu_dev, baked_nrm, nrm, (uint64_t)corners * 3 * sizeof(float), gpu::Usage::Vertex);
    ensure_buffer(gpu_dev, baked_tan, tan, (uint64_t)corners * 4 * sizeof(float), gpu::Usage::Vertex);
    ensure_buffer(gpu_dev, baked_uv, uv, (uint64_t)corners * 2 * sizeof(float), gpu::Usage::Vertex);
    // A map that wasn't baked still needs something bound (WebGPU wants every binding):
    // one texel of its neutral value, white paint or a flat normal.
    static const uint8_t white[4] = {255, 255, 255, 255}, flat[4] = {128, 128, 255, 255};
    gpu::release_texture(baked_color_tex);
    gpu::release_texture(baked_normal_tex);
    baked_color_tex = color_rgba ? gpu::create_sampled_texture(gpu_dev, res, res, color_rgba, true)
                                 : gpu::create_sampled_texture(gpu_dev, 1, 1, white, true);
    baked_normal_tex = normal_rgba ? gpu::create_sampled_texture(gpu_dev, res, res, normal_rgba, true)
                                   : gpu::create_sampled_texture(gpu_dev, 1, 1, flat, true);
}

void Renderer::draw_baked(const Camera& cam, int w, int h, bool use_normal, bool use_color, bool flip_green) {
    if (!baked_corners || !baked_pipeline.handle) return;
    BakedParamsGPU p;
    cam.get_view_matrix(p.view);
    cam.get_projection_matrix(p.proj, (float)w / (float)h);
    p.use_normal = use_normal ? 1.0f : 0.0f;
    p.use_color = use_color ? 1.0f : 0.0f;
    p.flip_green = flip_green ? 1.0f : 0.0f;
    p.matcap_contrast = matcap_contrast;
    gpu::write_buffer(gpu_dev, baked_ubo, 0, &p, sizeof p);

    gpu::RenderTarget target; target.width = w; target.height = h;
    gpu::RenderPass rp = gpu::begin_render_pass(gpu_dev, target);
    gpu::set_pipeline(rp, baked_pipeline);
    gpu::BindBufferEntry be[] = {{ 63, &baked_ubo, sizeof(BakedParamsGPU) }};
    gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, baked_pipeline, be, 1, &baked_color_tex, &baked_normal_tex);
    gpu::set_bind_group(rp, baked_pipeline, grp);
    gpu::set_vertex_buffer(rp, 0, baked_pos);
    gpu::set_vertex_buffer(rp, 1, baked_nrm);
    gpu::set_vertex_buffer(rp, 2, baked_tan);
    gpu::set_vertex_buffer(rp, 3, baked_uv);
    gpu::draw(rp, baked_corners);
    gpu::end_render_pass(rp);
    gpu::release_bind_group(grp);
}

// ---- Entity-id pick pass (renders into the shared screen offscreen target) ----

void Renderer::pick_begin(const Camera& cam, int w, int h) {
    create_screen_buffers(w, h);

    // Pick writes only depth (att 0) + id (att 2); attachments 1 (normal) and 3
    // (bary) are disabled so the brush data there is left intact.
    gpu::OffscreenPassDesc d;
    d.color[0].enabled = true;  d.color[0].clear = true;  d.color[0].f[0] = 1000.0f; // linear depth
    d.color[1].enabled = false;
    d.color[2].enabled = true;  d.color[2].clear = true;  d.color[2].is_uint = true;  // id (0 = none)
    d.color[3].enabled = false;
    d.clear_depth = true;
    pick_pass = gpu::begin_offscreen_pass(gpu_dev, screen_target, d);
    gpu::set_pipeline(pick_pass, pick_pipeline);

    // view/proj are constant across the pass; cache them so each pick_draw can write
    // them (+ its own id) into its own per-draw UBO. Reset the pool cursor.
    cam.get_view_matrix(pick_view);
    cam.get_projection_matrix(pick_proj, (float)w / (float)h);
    pick_slot = 0;
}

void Renderer::pick_draw(uint32_t entity_id, const gpu::Buffer& pos_vbo, const gpu::Buffer& ebo_, uint32_t index_count) {
    if (!pos_vbo.handle || index_count == 0) return;
    const uint32_t slot = pick_params_(entity_id);
    gpu::set_bind_group(pick_pass, pick_pipeline, pick_bgs[slot]);
    gpu::set_vertex_buffer(pick_pass, 0, pos_vbo);
    gpu::set_index_buffer(pick_pass, ebo_);
    gpu::draw_indexed_sliced(pick_pass, index_count);
}

// After every pick_draw: the pass stays on the copies' pipeline.
void Renderer::pick_copies(PartSource& s) {
    if (s.gpu.index_count == 0 || !pick_inst_pipeline.handle) return;
    for (PartSource::Batch* b : {&s.solid, &s.ghost}) {
        if (b->now.empty()) continue;
        const uint32_t slot = pick_params_(0);
        gpu::set_pipeline(pick_pass, pick_inst_pipeline);
        gpu::set_bind_group(pick_pass, pick_inst_pipeline, pick_inst_bgs[slot]);
        gpu::set_vertex_buffer(pick_pass, 0, s.gpu.vbo_pos);
        gpu::set_vertex_buffer(pick_pass, 1, b->buf);
        gpu::set_index_buffer(pick_pass, s.gpu.ebo);
        gpu::draw_indexed_instanced(pick_pass, s.gpu.index_count, (uint32_t)b->now.size());
    }
}

uint32_t Renderer::pick_params_(uint32_t entity_id) {
    // Grow the per-draw UBO/bind-group pool on demand. Distinct buffer per draw so the
    // per-entity id survives WebGPU's queue-timeline writeBuffer (see renderer.h note).
    if (pick_slot >= pick_ubos.size()) {
        pick_ubos.push_back(gpu::create_buffer(gpu_dev, nullptr, sizeof(PickParamsGPU), gpu::Usage::Uniform));
        gpu::BindBufferEntry be[] = {{ 63, &pick_ubos.back(), sizeof(PickParamsGPU) }};
        pick_bgs.push_back(gpu::create_bind_group(gpu_dev, pick_pipeline, be, 1));
        pick_inst_bgs.push_back(gpu::create_bind_group(gpu_dev, pick_inst_pipeline, be, 1));
    }
    gpu::Buffer& ubo = pick_ubos[pick_slot];
    gpu::write_buffer(gpu_dev, ubo, 0,   pick_view, sizeof pick_view);
    gpu::write_buffer(gpu_dev, ubo, 64,  pick_proj, sizeof pick_proj);
    gpu::write_buffer(gpu_dev, ubo, 128, &entity_id, sizeof entity_id);
    return pick_slot++;
}

void Renderer::pick_end() {
    gpu::end_render_pass(pick_pass);   // rebinds the default framebuffer
    // Pool (UBOs + bind groups) is retained for reuse across picks.
}

void Renderer::read_id_region(int x, int y, int w, int h, uint32_t* out) {
    // Entity ids live in attachment 2 (same R32UI buffer as triangle ids).
    read_triid_region(x, y, w, h, out);
}

// Brush-cursor tint from hardness: pale lime (soft) -> bright orange (mid) ->
// bluish purple (hard). Shared by the ring and by the mirror crosshair, which
// inverts it, and by the size bar in the brush dock (ui_skin.cpp) — so they all
// come from one place or they drift apart.
void brush_cursor_rgb(float hardness, float* out) {
    float hh = std::max(0.0f, std::min(1.0f, hardness));
    if (hh < 0.5f) {
        float t = hh * 2.0f;
        out[0] = 0.72f * (1.0f - t) + 1.00f * t;
        out[1] = 1.00f * (1.0f - t) + 0.55f * t;
        out[2] = 0.58f * (1.0f - t) + 0.10f * t;
    } else {
        float t = (hh - 0.5f) * 2.0f;
        out[0] = 1.00f * (1.0f - t) + 0.55f * t;
        out[1] = 0.55f * (1.0f - t) + 0.40f * t;
        out[2] = 0.10f * (1.0f - t) + 0.95f * t;
    }
}

void Renderer::draw_cursor(const Camera& cam, float cx, float cy, float radius,
                           float nx, float ny, float nz, float hardness, float strength,
                           int w, int h, bool on_model, const float* tint) {
    // Hardness is the tint alone; the ring's weight is strength's (below). The opacity
    // used to ride hardness too (0.75..0.90) and is held at that range's middle.
    float rgb[3];
    brush_cursor_rgb(hardness, rgb);
    if (tint) { rgb[0] = tint[0]; rgb[1] = tint[1]; rgb[2] = tint[2]; }
    float cr = rgb[0], cg = rgb[1], cb = rgb[2];
    const float ca = 0.825f;

    // Camera basis in world space (matches brush.cpp apply_move derivation)
    Vec3 cam_pos = cam.get_position();
    Vec3 cam_fwd = (cam.target - cam_pos).normalized();
    Vec3 world_up = {0, 1, 0};
    Vec3 cam_right = cam_fwd.cross(world_up).normalized();
    Vec3 cam_up = cam_right.cross(cam_fwd).normalized();

    gpu::RenderTarget target;          // fbo 0 (default framebuffer), no clear
    target.width = w; target.height = h;
    gpu::RenderPass rp = gpu::begin_render_pass(gpu_dev, target);

    // ---- Shadow disc first (under the ring). Tinted with brush color, muted. ----
    {
        ShadowParamsGPU sp{};
        sp.center[0] = cx; sp.center[1] = cy;
        sp.radius = radius;
        sp.screenSize[0] = (float)w; sp.screenSize[1] = (float)h;
        sp.color[0] = cr * 0.5f; sp.color[1] = cg * 0.5f; sp.color[2] = cb * 0.5f; sp.color[3] = 0.22f;
        gpu::write_buffer(gpu_dev, shadow_ubo, 0, &sp, sizeof sp);
        gpu::set_pipeline(rp, shadow_pipeline);
        gpu::BindBufferEntry be[] = {{ 63, &shadow_ubo, sizeof(ShadowParamsGPU) }};
        gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, shadow_pipeline, be, 1);
        gpu::set_bind_group(rp, shadow_pipeline, grp);
        gpu::set_vertex_buffer(rp, 0, shadow_vbuf);
        gpu::draw(rp, CURSOR_SEGS * 3);
        gpu::release_bind_group(grp);
    }

    // ---- Ring ----
    {
        gpu::set_pipeline(rp, cursor_pipeline);
        gpu::BindBufferEntry be[] = {{ 63, &cursor_ubo, sizeof(CursorParamsGPU) }};
        gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, cursor_pipeline, be, 1);
        gpu::set_bind_group(rp, cursor_pipeline, grp);
        gpu::set_vertex_buffer(rp, 0, cursor_vbuf);

        CursorParamsGPU cp{};
        cp.center[0] = cx; cp.center[1] = cy;
        cp.screenSize[0] = (float)w; cp.screenSize[1] = (float)h;
        cp.normal[0] = nx; cp.normal[1] = ny; cp.normal[2] = nz; cp.radius = radius;
        cp.camRight[0] = cam_right.x; cp.camRight[1] = cam_right.y; cp.camRight[2] = cam_right.z;
        // Strength weighs the outer ring: 0.70x the old 2.5 px line at none, 1.15x at
        // half, 1.4x at full, linear between. The front boost scales with it so the
        // ring keeps its shape.
        float ss = std::max(0.0f, std::min(1.0f, strength));
        float weight = ss < 0.5f ? 0.70f + 0.90f * ss : 1.15f + 0.50f * (ss - 0.5f);
        cp.baseThick = 2.5f * weight;
        cp.camUp[0] = cam_up.x; cp.camUp[1] = cam_up.y; cp.camUp[2] = cam_up.z;
        cp.frontBoost = 3.0f * weight;
        cp.camFwd[0] = cam_fwd.x; cp.camFwd[1] = cam_fwd.y; cp.camFwd[2] = cam_fwd.z;
        cp.color[0] = cr; cp.color[1] = cg; cp.color[2] = cb; cp.color[3] = ca;
        gpu::write_buffer(gpu_dev, cursor_ubo, 0, &cp, sizeof cp);
        gpu::draw(rp, (CURSOR_SEGS + 1) * 2);
        gpu::release_bind_group(grp);
    }

    // ---- Crosshair (X at center, on-model only) ----
    if (on_model) {
        CrosshairParamsGPU xp{};
        xp.center[0] = cx; xp.center[1] = cy;
        xp.screenSize[0] = (float)w; xp.screenSize[1] = (float)h;
        xp.color[0] = cr * 1.4f; xp.color[1] = cg * 1.4f; xp.color[2] = cb * 1.4f; xp.color[3] = 1.0f;
        gpu::write_buffer(gpu_dev, crosshair_ubo, 0, &xp, sizeof xp);
        gpu::set_pipeline(rp, crosshair_pipeline);
        gpu::BindBufferEntry be[] = {{ 63, &crosshair_ubo, sizeof(CrosshairParamsGPU) }};
        gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, crosshair_pipeline, be, 1);
        gpu::set_bind_group(rp, crosshair_pipeline, grp);
        gpu::set_vertex_buffer(rp, 0, crosshair_vbuf);
#if defined(CHISEL_BACKEND_GL)
        glLineWidth(3.0f);                    // GL-only nicety (WebGPU ignores line width)
#endif
        gpu::draw(rp, 8);
#if defined(CHISEL_BACKEND_GL)
        glLineWidth(1.0f);
#endif
        gpu::release_bind_group(grp);
    }

    gpu::end_render_pass(rp);
}

void Renderer::draw_mirror_cursor(float cx, float cy, float hardness, float alpha,
                                  int w, int h) {
    // The symmetry lobe gets the crosshair alone, no ring: it marks where the
    // second dab lands, but its radius/hardness reading would only duplicate the
    // ring already under the pen. Inverse tint so it never reads as the live one.
    float rgb[3];
    brush_cursor_rgb(hardness, rgb);

    gpu::RenderTarget target;          // fbo 0 (default framebuffer), no clear
    target.width = w; target.height = h;
    gpu::RenderPass rp = gpu::begin_render_pass(gpu_dev, target);

    CrosshairParamsGPU xp{};
    xp.center[0] = cx; xp.center[1] = cy;
    xp.screenSize[0] = (float)w; xp.screenSize[1] = (float)h;
    xp.color[0] = 1.0f - rgb[0];
    xp.color[1] = 1.0f - rgb[1];
    xp.color[2] = 1.0f - rgb[2];
    xp.color[3] = alpha;
    gpu::write_buffer(gpu_dev, crosshair_ubo, 0, &xp, sizeof xp);
    gpu::set_pipeline(rp, crosshair_pipeline);
    gpu::BindBufferEntry be[] = {{ 63, &crosshair_ubo, sizeof(CrosshairParamsGPU) }};
    gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, crosshair_pipeline, be, 1);
    gpu::set_bind_group(rp, crosshair_pipeline, grp);
    gpu::set_vertex_buffer(rp, 0, crosshair_vbuf);
#if defined(CHISEL_BACKEND_GL)
    glLineWidth(3.0f);                    // GL-only nicety (WebGPU ignores line width)
#endif
    gpu::draw(rp, 8);
#if defined(CHISEL_BACKEND_GL)
    glLineWidth(1.0f);
#endif
    gpu::release_bind_group(grp);

    gpu::end_render_pass(rp);
}

// ---- Screen Buffer FBO ----

void Renderer::create_screen_buffers(int w, int h) {
    if (screen_target.color_count) {   // already created → just resize
        resize_screen_buffers(w, h);
        return;
    }
    // Attachments: 0 linear depth (R32F), 1 world normal (RGB16F), 2 triangle id
    // (R32UI), 3 barycentrics (RG16F) + a depth/stencil RBO for z-test.
    gpu::TexFormat fmts[] = { gpu::TexFormat::R32F, gpu::TexFormat::RGB16F,
                              gpu::TexFormat::R32UI, gpu::TexFormat::RG16F };
    screen_target = gpu::create_offscreen_target(gpu_dev, w, h, fmts, 4);
}

void Renderer::resize_screen_buffers(int w, int h) {
    gpu::resize_offscreen_target(gpu_dev, screen_target, w, h);
}

void Renderer::upload_screen_mesh(const Mesh& mesh) {
    // The screen pass reads the working buffers directly; all it needs is the count.
    screen_tri_count = mesh.tri_count();
}

void Renderer::render_screen_buffers(const Camera& cam, int w, int h) {
    create_screen_buffers(w, h);

    // Clear: depth→max, normal→0, triid→0xFFFFFFFF (no triangle), bary→0.
    gpu::OffscreenPassDesc d;
    d.color[0].clear = true; d.color[0].f[0] = 1000.0f;
    d.color[1].clear = true;
    d.color[2].clear = true; d.color[2].is_uint = true; d.color[2].u[0] = 0xFFFFFFFFu;
    d.color[3].clear = true;
    d.clear_depth = true;
    gpu::RenderPass rp = gpu::begin_offscreen_pass(gpu_dev, screen_target, d);
    gpu::set_pipeline(rp, screen_pipeline);

    ScreenParamsGPU p;
    cam.get_view_matrix(p.view);
    cam.get_projection_matrix(p.proj, (float)w / (float)h);
    gpu::write_buffer(gpu_dev, screen_ubo, 0, &p, sizeof p);
    // The live working buffers, so GPU-side writes (in-place undo/redo, compute
    // kernels) are picked against as they are now, with nothing to refresh.
    gpu::BindBufferEntry be[] = {
        { 63, &screen_ubo, sizeof(ScreenParamsGPU) },
        { 10, &ebo, 0 }, { 11, &vbo_pos, 0 }, { 12, &vbo_norm, 0 },
    };
    gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, screen_pipeline, be, 4);
    gpu::set_bind_group(rp, screen_pipeline, grp);
    gpu::draw_sliced(rp, screen_tri_count * 3);
    gpu::end_render_pass(rp);   // rebinds the default framebuffer
    gpu::release_bind_group(grp);

    // Kick the async plane reads right behind the render (queue order guarantees the
    // copies see this pass's output even if a pick pass overwrites the FBO later).
    // poll_plane_reads() lands them; until then sample_* report not-ready.
    for (int i = 0; i < 3; ++i)
        if (plane_tk[i]) { gpu::ticket_drop(gpu_dev, plane_tk[i]); plane_tk[i] = 0; }
    // After a stroke the camera hasn't moved, so the planes already here are still right
    // everywhere but the strip just sculpted, the same data the stroke itself sampled.
    // Where the read is asynchronous (Windows GL, WebGPU) they stay readable until the new
    // ones land: invalidating them left 3-5 frames with nothing under the cursor, and a
    // ring moving off a fresh stroke snapped shape when the data came back (2026-11-12).
    // Anything that moved the camera or resized still invalidates, as before.
    const float cam_key[10] = { cam.target.x, cam.target.y, cam.target.z, cam.distance,
                                cam.yaw, cam.pitch, cam.fov, cam.perspective ? 1.0f : 0.0f,
                                (float)w, (float)h };
    const bool same_view = std::memcmp(cam_key, plane_cam_key, sizeof cam_key) == 0;
    std::memcpy(plane_cam_key, cam_key, sizeof cam_key);
    const bool keep = keep_planes_next_kick && same_view && plane_valid
                   && plane_w == w && plane_h == h;
    keep_planes_next_kick = false;
    if (!keep) plane_valid = false;
    plane_tk[0] = gpu::read_target_region_async(gpu_dev, screen_target, 0, 0, 0, w, h);
    plane_tk[1] = gpu::read_target_region_async(gpu_dev, screen_target, 1, 0, 0, w, h);
    plane_tk[2] = gpu::read_target_region_async(gpu_dev, screen_target, 2, 0, 0, w, h);
    plane_kick_w = w; plane_kick_h = h;
    plane_pending = true;

    // On WebGPU and GL/Windows nothing is ready yet and this no-ops (the per-frame poll
    // lands them a frame or two later); GL elsewhere reads synchronously, so it lands here.
    poll_plane_reads();
}

void Renderer::poll_plane_reads() {
    if (!plane_pending) return;
    for (int i = 0; i < 3; ++i)
        if (plane_tk[i] && !gpu::ticket_ready(gpu_dev, plane_tk[i])) return;
    size_t px = (size_t)plane_kick_w * plane_kick_h;
#if defined(_WIN32) && !defined(CHISEL_BACKEND_WEBGPU)
    // One plane per call (= per frame) on Windows GL. Copying all three out at once is
    // ~39 MB at 1920x1017 and pushed the frame three after every pen-up 2-3 ms past the
    // 13.3 ms vsync budget (CHISEL_PERF, 2026-11-12): a dropped frame, so a moving ring
    // stalled and then jumped. The cursor keeps its last normal until all three land.
    for (int i = 0; i < 3; ++i) {
        if (!plane_tk[i]) continue;
        bool ok = px > 0;
        if (i == 0) { plane_depth.resize(px);
                      ok &= gpu::ticket_take(gpu_dev, plane_tk[0], plane_depth.data(), px * sizeof(float)); }
        if (i == 1) { plane_norm.resize(px * 3);
                      ok &= gpu::ticket_take(gpu_dev, plane_tk[1], plane_norm.data(), px * 3 * sizeof(float)); }
        if (i == 2) { plane_triid.resize(px);
                      ok &= gpu::ticket_take(gpu_dev, plane_tk[2], plane_triid.data(), px * sizeof(uint32_t)); }
        plane_tk[i] = 0;
        plane_split_ok = (i == 0 ? ok : (plane_split_ok && ok));
        if (plane_tk[0] || plane_tk[1] || plane_tk[2]) return;   // the rest next frame
        break;
    }
    plane_pending = false;
    plane_w = plane_kick_w; plane_h = plane_kick_h;
    plane_valid = plane_split_ok;
    return;
#endif
    plane_depth.resize(px);
    plane_norm.resize(px * 3);
    plane_triid.resize(px);
    bool ok = px > 0;
    ok &= gpu::ticket_take(gpu_dev, plane_tk[0], plane_depth.data(), px * sizeof(float));
    ok &= gpu::ticket_take(gpu_dev, plane_tk[1], plane_norm.data(),  px * 3 * sizeof(float));
    ok &= gpu::ticket_take(gpu_dev, plane_tk[2], plane_triid.data(), px * sizeof(uint32_t));
    plane_tk[0] = plane_tk[1] = plane_tk[2] = 0;
    plane_pending = false;
    plane_w = plane_kick_w; plane_h = plane_kick_h;
    plane_valid = ok;
}

// Every plane-cache read refuses a non-finite value. A NaN normal or depth that got into
// the screen buffers (a vertex whose position or normal went bad) would otherwise be
// averaged into a brush's anchor and turn the whole dab into NaN positions, which then
// spread through the next dabs and smooths (2026-11-17: Clay at a grazing angle, a dab's
// square of verts "sent to 0,0,0"). NaN fails every comparison, so tests are written to
// pass only good values.
bool Renderer::sample_depth(int x, int y, float* out) {
    if (!plane_valid || x < 0 || y < 0 || x >= plane_w || y >= plane_h) return false;
    const float d = plane_depth[(size_t)y * plane_w + x];
    if (!std::isfinite(d)) return false;
    *out = d;
    return true;
}

bool Renderer::sample_depth_bilinear(float fx, float fy, float* out, float max_spread) {
    // Tap origin: the 2x2 whose centres bracket the sample point. Pixel centres sit
    // at +0.5, hence the shift before the floor.
    float sx = fx - 0.5f;
    float sy = fy - 0.5f;
    int x0 = (int)std::floor(sx);
    int y0 = (int)std::floor(sy);
    float tx = sx - (float)x0;
    float ty = sy - (float)y0;

    if (!plane_valid) return false;
    if (x0 < 0 || y0 < 0 || x0 + 1 >= plane_w || y0 + 1 >= plane_h) {
        // Against the buffer edge — no 2x2 available. Nearest, clamped.
        int cx = (int)fx, cy = (int)fy;
        return sample_depth(cx, cy, out);
    }

    float d[4];   // (x0,y0) (x1,y0) (x0,y1) (x1,y1)
    d[0] = plane_depth[(size_t)y0       * plane_w + x0];
    d[1] = plane_depth[(size_t)y0       * plane_w + x0 + 1];
    d[2] = plane_depth[(size_t)(y0 + 1) * plane_w + x0];
    d[3] = plane_depth[(size_t)(y0 + 1) * plane_w + x0 + 1];
    // A bad tap (see sample_depth): use the nearest tap alone, if that one is good.
    if (!(std::isfinite(d[0]) && std::isfinite(d[1]) && std::isfinite(d[2]) && std::isfinite(d[3]))) {
        int cx = (int)fx, cy = (int)fy;
        return sample_depth(cx, cy, out);
    }

    // Discontinuity guard: if the quad straddles two surfaces, interpolating lands
    // between them (on neither). Fall back to the nearest tap, which is at least a
    // real point on a real surface. Always so with the empty background (cleared to 1000)
    // in the quad: at the outline a blend put a Draw line's point 300 units behind the model.
    {
        float dmin = d[0], dmax = d[0];
        for (int i = 1; i < 4; ++i) {
            if (d[i] < dmin) dmin = d[i];
            if (d[i] > dmax) dmax = d[i];
        }
        if (dmax >= 500.0f || (max_spread > 0.0f && dmax - dmin > max_spread)) {
            int nx = (tx < 0.5f) ? 0 : 1;
            int ny = (ty < 0.5f) ? 0 : 1;
            *out = d[ny * 2 + nx];
            return true;
        }
    }

    float top = d[0] + (d[1] - d[0]) * tx;
    float bot = d[2] + (d[3] - d[2]) * tx;
    *out = top + (bot - top) * ty;
    return true;
}

bool Renderer::sample_normal(int x, int y, float out[3]) {
    if (!plane_valid || x < 0 || y < 0 || x >= plane_w || y >= plane_h) return false;
    size_t i = ((size_t)y * plane_w + x) * 3;
    const float nx = plane_norm[i + 0], ny = plane_norm[i + 1], nz = plane_norm[i + 2];
    if (!(std::isfinite(nx) && std::isfinite(ny) && std::isfinite(nz))) return false;
    out[0] = nx; out[1] = ny; out[2] = nz;
    return true;
}

bool Renderer::sample_triid(int x, int y, uint32_t* out) {
    if (!plane_valid || x < 0 || y < 0 || x >= plane_w || y >= plane_h) return false;
    *out = plane_triid[(size_t)y * plane_w + x];
    return true;
}

void Renderer::read_depth_region(int x, int y, int w, int h, float* out) {
    gpu::read_target_region(gpu_dev, screen_target, 0, x, y, w, h, out);
}

bool Renderer::sample_area_normal(int cx, int cy, int radius_px, float out[3],
                                  float out_avg[3]) {
    // Sampling radius is deliberately smaller than the dab (the caller scales it):
    // averaged over the FULL dab the plane stops following real curvature and Clay
    // starts flattening spheres. Capped so a huge brush doesn't scan a multi-
    // megapixel disc of the plane cache per dab.
    int r = radius_px;
    if (r < 2) r = 2;
    if (r > 48) r = 48;

    int x0 = cx - r, y0 = cy - r;
    int side = 2 * r + 1;

    // Clip to the buffer, then index whatever survives.
    if (!plane_valid) return false;
    if (x0 < 0) { side += x0; x0 = 0; }
    if (y0 < 0) { side += y0; y0 = 0; }
    int side_x = side, side_y = side;
    if (x0 + side_x > plane_w) side_x = plane_w - x0;
    if (y0 + side_y > plane_h) side_y = plane_h - y0;
    if (side_x <= 0 || side_y <= 0) return false;

    float inv_r = 1.0f / (float)r;
    float ax = 0.0f, ay = 0.0f, az = 0.0f;
    float apx = 0.0f, apy = 0.0f, ad = 0.0f, wsum = 0.0f;
    int hits = 0;
    for (int y = 0; y < side_y; y++) {
        for (int x = 0; x < side_x; x++) {
            float dx = (float)(x0 + x - cx) * inv_r;
            float dy = (float)(y0 + y - cy) * inv_r;
            float d2 = dx * dx + dy * dy;
            if (d2 > 1.0f) continue;                 // disc, not box
            float nx, ny, nz;
            size_t i = ((size_t)(y0 + y) * plane_w + (x0 + x)) * 3;
            nx = plane_norm[i]; ny = plane_norm[i + 1]; nz = plane_norm[i + 2];
            // Background clears to zero, so length is the on-model test — no second
            // region read of the triid attachment just to reject off-mesh texels.
            // Written so a NaN fails it (`< 0.25f` let NaN through: it poisoned the
            // whole disc, see sample_depth).
            // (The upper bound rejects an infinite one the same way.)
            const float l2 = nx * nx + ny * ny + nz * nz;
            if (!(l2 >= 0.25f && l2 <= 4.0f)) continue;
            float depth = 0.0f;
            if (out_avg) {
                depth = plane_depth[(size_t)(y0 + y) * plane_w + (x0 + x)];
                if (!std::isfinite(depth)) continue;
            }
            float w = 1.0f - d2;                     // smooth, centre-weighted
            ax += nx * w; ay += ny * w; az += nz * w;
            if (out_avg) {
                apx += (float)(x0 + x) * w;
                apy += (float)(y0 + y) * w;
                ad  += depth * w;
                wsum += w;
            }
            hits++;
        }
    }
    if (hits == 0) return false;
    float len = std::sqrt(ax * ax + ay * ay + az * az);
    if (len < 1e-6f) return false;                   // taps cancelled out (fold/edge)
    out[0] = ax / len; out[1] = ay / len; out[2] = az / len;
    if (out_avg) {
        if (wsum < 1e-6f) return false;
        out_avg[0] = apx / wsum; out_avg[1] = apy / wsum; out_avg[2] = ad / wsum;
    }
    return true;
}

void Renderer::read_normal_region(int x, int y, int w, int h, float* out) {
    gpu::read_target_region(gpu_dev, screen_target, 1, x, y, w, h, out);
}

void Renderer::read_triid_region(int x, int y, int w, int h, uint32_t* out) {
    gpu::read_target_region(gpu_dev, screen_target, 2, x, y, w, h, out);
}

void Renderer::read_bary_region(int x, int y, int w, int h, float* out) {
    gpu::read_target_region(gpu_dev, screen_target, 3, x, y, w, h, out);
}

void Renderer::draw_debug_mesh(const Camera& cam, const Mesh& mesh, int w, int h) {
    uint32_t tc = mesh.tri_count();

    // Stale-cache guard: if the mesh's topology changed while the overlay stayed
    // on (multires level switch, remesh, merge), the cached edge buffer no longer
    // matches — rebuild instead of drawing garbage edges against the new verts.
    if (debug_edge_src_tris != tc) debug_edge_count = 0;

    // Build the edge-pair SSBO lazily (rebuilt after invalidate). Unique
    // undirected edges only — each interior edge is shared by two tris, and a
    // double-drawn ribbon would double-blend its AA fringe.
    if (debug_edge_count == 0) {
        std::unordered_set<uint64_t> seen;
        seen.reserve((size_t)tc * 2);
        std::vector<uint32_t> edges;
        edges.reserve((size_t)tc * 3);          // E ≈ 1.5·T for a closed mesh
        // Quad flow: a quad's hidden diagonal isn't drawn, so the wire shows quads.
        std::vector<int32_t> mate;
        const bool quads = mesh.quad_mates(mate);
        for (uint32_t i = 0; i < tc; i++) {
            for (int k = 0; k < 3; k++) {
                if (quads && mate[i] >= 0 && mesh.quad_diag[i] == k) continue;
                uint32_t a = mesh.indices[i*3+k], b = mesh.indices[i*3+(k+1)%3];
                uint64_t key = (a < b) ? ((uint64_t)a << 32 | b) : ((uint64_t)b << 32 | a);
                if (!seen.insert(key).second) continue;
                edges.push_back(a); edges.push_back(b);
            }
        }
        debug_edge_count    = (uint32_t)edges.size();
        debug_edge_src_tris = tc;
        ensure_buffer(gpu_dev, debug_edge_vbo, edges.data(),
                      edges.size() * sizeof(uint32_t), gpu::Usage::Storage);
        // Cache the mesh extent for the zoom-adaptive width below. Positions
        // drift while sculpting but the scale doesn't move much between
        // topology rebuilds, and this is only a line-width heuristic.
        Vec3 c; mesh.compute_bounding_sphere(c, debug_mesh_radius);
    }

    DebugParamsGPU p;
    cam.get_view_matrix(p.view);
    cam.get_projection_matrix(p.proj, (float)w / (float)h);
    p.viewport[0] = (float)w;
    p.viewport[1] = (float)h;
    // Zoom-adaptive width: 2px while the model fills the view (3px read heavy on
    // dense meshes, 2026-11-27), swelling up to
    // 2.5× as its projected diameter shrinks below ~600px so the wireframe
    // stays readable from afar. ppwu measured at the orbit target — algebraically the
    // old `0.5*proj[0]*w` under ortho, but that identity breaks under perspective
    // (proj[0] there is the scale at depth 1, not at the model).
    float ppwu    = 0.5f * (float)h / cam.half_height();
    float diam_px = std::max(2.0f * debug_mesh_radius * ppwu, 1.0f);
    float swell   = std::min(std::max(600.0f / diam_px, 1.0f), 2.5f);
    p.half_width_px  = 1.0f * swell;
    // NDC bias in place of glPolygonOffset: clears the surface for tilts up to
    // ~70° at this width; ~1% of a unit-radius model's depth, so hidden lines
    // stay hidden except at extreme grazing angles.
    p.depth_bias_ndc = 2.5e-4f;
    gpu::write_buffer(gpu_dev, debug_edge_ubo, 0, &p, sizeof p);

    // No vertex/index buffers — the vertex stage pulls from the two SSBOs and
    // expands each edge into a 6-vertex screen-space ribbon (AA in the frag).
    gpu::RenderTarget target;          // fbo 0 (default framebuffer), no clear
    target.width = w; target.height = h;
    gpu::RenderPass rp = gpu::begin_render_pass(gpu_dev, target);
    gpu::set_pipeline(rp, debug_edge_pipeline);
    gpu::BindBufferEntry be[] = {
        { 0,  &vbo_pos,        vbo_pos.size },
        { 1,  &debug_edge_vbo, debug_edge_vbo.size },
        { 63, &debug_edge_ubo, sizeof(DebugParamsGPU) },
    };
    gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, debug_edge_pipeline, be, 3);
    gpu::set_bind_group(rp, debug_edge_pipeline, grp);
    gpu::draw(rp, (debug_edge_count / 2u) * 6u);
    gpu::end_render_pass(rp);
    gpu::release_bind_group(grp);
}

void Renderer::overlay_line(const Vec3& a, const Vec3& b, uint32_t rgba, float width_px, float pull, bool xray) {
    std::vector<float>& q = xray ? ov_xray : ov_depth;
    float bits;
    std::memcpy(&bits, &rgba, sizeof bits);
    q.insert(q.end(), {a.x, a.y, a.z, b.x, b.y, b.z, bits, width_px, pull, 0.0f});
}

void Renderer::overlay_tri(const Vec3& a, const Vec3& b, const Vec3& c, uint32_t rgba, float pull) {
    float bits;
    std::memcpy(&bits, &rgba, sizeof bits);
    ov_tris.insert(ov_tris.end(), {a.x, a.y, a.z, bits, pull, b.x, b.y, b.z, bits, pull, c.x, c.y, c.z, bits, pull});
}

// Grows only (to a power of two): the overlay's size changes every frame.
static void ensure_capacity(gpu::Device& dev, gpu::Buffer& b, const void* data, uint64_t bytes) {
    if (!b.handle || b.size < bytes) {
        uint64_t cap = 4096;
        while (cap < bytes) cap *= 2;
        gpu::release_buffer(b);
        b = gpu::create_buffer(dev, nullptr, cap, gpu::Usage::Storage);
    }
    gpu::write_buffer(dev, b, 0, data, bytes);
}

void Renderer::flush_overlay(const Camera& cam, int w, int h) {
    const uint32_t nx = (uint32_t)(ov_xray.size() / 10), nd = (uint32_t)(ov_depth.size() / 10);
    const uint32_t nt = (uint32_t)(ov_tris.size() / 5);
    if (nx + nd + nt == 0 || w <= 0 || h <= 0) { ov_xray.clear(); ov_depth.clear(); ov_tris.clear(); return; }
    DebugParamsGPU p{};
    cam.get_view_matrix(p.view);
    cam.get_projection_matrix(p.proj, (float)w / (float)h);
    p.viewport[0] = (float)w;
    p.viewport[1] = (float)h;
    gpu::write_buffer(gpu_dev, ov_ubo, 0, &p, sizeof p);
    // One buffer for both kinds of line, x-ray first: the draws take their ranges.
    ov_xray.insert(ov_xray.end(), ov_depth.begin(), ov_depth.end());
    if (nx + nd) ensure_capacity(gpu_dev, ov_seg_buf, ov_xray.data(), ov_xray.size() * sizeof(float));
    if (nt) ensure_capacity(gpu_dev, ov_tri_buf, ov_tris.data(), ov_tris.size() * sizeof(float));

    gpu::RenderTarget target;          // fbo 0 (default framebuffer), no clear: the scene's depth stays
    target.width = w; target.height = h;
    gpu::RenderPass rp = gpu::begin_render_pass(gpu_dev, target);
    gpu::BindGroup gt{}, gx{}, gd{};
    if (nt) {
        gpu::BindBufferEntry be[] = {{ 0, &ov_tri_buf, ov_tri_buf.size }, { 63, &ov_ubo, sizeof(DebugParamsGPU) }};
        gt = gpu::create_bind_group(gpu_dev, ov_tri_pipeline, be, 2);
        gpu::set_pipeline(rp, ov_tri_pipeline);
        gpu::set_bind_group(rp, ov_tri_pipeline, gt);
        gpu::draw(rp, nt);
    }
    gpu::BindBufferEntry bl[] = {{ 0, &ov_seg_buf, ov_seg_buf.size }, { 63, &ov_ubo, sizeof(DebugParamsGPU) }};
    if (nx) {
        gx = gpu::create_bind_group(gpu_dev, ov_line_xray, bl, 2);
        gpu::set_pipeline(rp, ov_line_xray);
        gpu::set_bind_group(rp, ov_line_xray, gx);
        gpu::draw(rp, nx * 6u);
    }
    if (nd) {
        gd = gpu::create_bind_group(gpu_dev, ov_line_depth, bl, 2);
        gpu::set_pipeline(rp, ov_line_depth);
        gpu::set_bind_group(rp, ov_line_depth, gd);
        gpu::draw(rp, nd * 6u, nx * 6u);
    }
    gpu::end_render_pass(rp);
    if (nt) gpu::release_bind_group(gt);
    if (nx) gpu::release_bind_group(gx);
    if (nd) gpu::release_bind_group(gd);
    ov_xray.clear(); ov_depth.clear(); ov_tris.clear();
}
