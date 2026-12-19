// color_paint.wgsl
// Port of src/compute_color.cpp (color_paint_src). Paint (vpaint) brush: per-dab
// world-distance check, dual anchor (mirror), lerps a packed RGBA8 albedo toward the
// brush colour and writes the colour buffer directly, appending touched verts to the
// compact dirty list. One owning invocation per vertex → no atomics on the colour
// buffer (the dirty counter is the only atomic). See CONVENTIONS.md.
//
// Bindings mirror the ComputeBinding enum in include/compute.h:
//   0 positions (read)   6 dirty (read_write)   12 mask (read)
//   28 color (read_write)   55 decal (read)      63 params UBO (BIND_PARAMS)

struct Params {
    anchor_a       : vec3<f32>,   // world_radius packs into .w
    world_radius   : f32,
    anchor_b       : vec3<f32>,   // hardness packs into .w
    hardness       : f32,
    paint_color    : vec3<f32>,   // paint_strength packs into .w
    paint_strength : f32,
    use_b          : u32,
    vertex_count   : u32,
    paint_alpha    : f32,         // target coverage: 1 = paint, 0 = erase to transparent
    decal          : u32,         // 1 = stamp the decal's own colours (see decal_sample)
};

struct DirtyRegion {
    base : u32,   // word offset of this dab's region inside the arena
    cap  : u32,   // ids it can hold; the counter deliberately runs past this
    block_mode : u32,   // 1 = dispatch is one workgroup per active block
    _p1  : u32,
};

@group(0) @binding(0)  var<storage, read>       positions : array<f32>;
@group(0) @binding(6)  var<storage, read_write> dirty     : array<atomic<u32>>;
@group(0) @binding(12) var<storage, read>       mask_buf  : array<f32>;
@group(0) @binding(28) var<storage, read_write> color_buf : array<u32>;
@group(0) @binding(45) var<storage, read>       block_list : array<u32>;
@group(0) @binding(61) var<uniform>             DR        : DirtyRegion;
@group(0) @binding(63) var<uniform>             P         : Params;

// --- shared brush-alpha stamp (keep byte-identical across every dab kernel) ---
struct AlphaParams {
    tangent      : vec3<f32>,
    inv_diameter : f32,
    bitangent    : vec3<f32>,
    enabled      : u32,
    tex_w        : u32,
    tex_h        : u32,
    _apad0       : u32,
    _apad1       : u32,
};
@group(0) @binding(40) var<storage, read> alpha_tex : array<f32>;
@group(0) @binding(62) var<uniform>       AP        : AlphaParams;
fn alpha_bilinear(u : f32, v : f32) -> f32 {
    let W = i32(AP.tex_w);
    let H = i32(AP.tex_h);
    let fx = u * f32(W) - 0.5;
    let fy = v * f32(H) - 0.5;
    let x0i = i32(floor(fx));
    let y0i = i32(floor(fy));
    let tx = fx - f32(x0i);
    let ty = fy - f32(y0i);
    let x0 = clamp(x0i, 0, W - 1);
    let y0 = clamp(y0i, 0, H - 1);
    let x1 = clamp(x0i + 1, 0, W - 1);
    let y1 = clamp(y0i + 1, 0, H - 1);
    let c00 = alpha_tex[y0 * W + x0];
    let c10 = alpha_tex[y0 * W + x1];
    let c01 = alpha_tex[y1 * W + x0];
    let c11 = alpha_tex[y1 * W + x1];
    return mix(mix(c00, c10, tx), mix(c01, c11, tx), ty);
}
fn sample_alpha(rel : vec3<f32>, mirrored : u32) -> f32 {
    if (AP.enabled == 0u) {
        return 1.0;
    }
    var tang = AP.tangent;
    var bitan = AP.bitangent;
    if (mirrored != 0u) {
        tang.x = -tang.x;
        bitan.x = -bitan.x;
    }
    let u = dot(rel, tang) * AP.inv_diameter + 0.5;
    let v = dot(rel, bitan) * AP.inv_diameter + 0.5;
    if (u < 0.0 || u > 1.0 || v < 0.0 || v > 1.0) {
        return 0.0;
    }
    return alpha_bilinear(u, v);
}
// --- end shared brush-alpha stamp ---

// Decal: the image's colours, premultiplied RGBA8, the same size as alpha_tex (which
// holds its shape). Only this kernel reads it.
@group(0) @binding(55) var<storage, read> decal_tex : array<u32>;
fn decal_bilinear(u : f32, v : f32) -> vec4<f32> {
    let W = i32(AP.tex_w);
    let H = i32(AP.tex_h);
    let fx = u * f32(W) - 0.5;
    let fy = v * f32(H) - 0.5;
    let x0i = i32(floor(fx));
    let y0i = i32(floor(fy));
    let tx = fx - f32(x0i);
    let ty = fy - f32(y0i);
    let x0 = clamp(x0i, 0, W - 1);
    let y0 = clamp(y0i, 0, H - 1);
    let x1 = clamp(x0i + 1, 0, W - 1);
    let y1 = clamp(y0i + 1, 0, H - 1);
    let c00 = unpack4x8unorm(decal_tex[y0 * W + x0]);
    let c10 = unpack4x8unorm(decal_tex[y0 * W + x1]);
    let c01 = unpack4x8unorm(decal_tex[y1 * W + x0]);
    let c11 = unpack4x8unorm(decal_tex[y1 * W + x1]);
    return mix(mix(c00, c10, tx), mix(c01, c11, tx), ty);
}
// A decal is projected straight along the view, as it shows on the cursor: tangent and
// bitangent are the camera's right and down (turned by the decal's spin), so a slanted
// surface stretches it like a projected sticker. The image's longer side spans the
// brush diameter and the other keeps its ratio. Depth is cut at a brush radius in front
// and behind, so it doesn't run through the whole model. Returns the colour (straight,
// not premultiplied) and in .a how much lands: the shape, 0 outside the rectangle.
fn decal_sample(rel : vec3<f32>, mirrored : u32) -> vec4<f32> {
    var tang = AP.tangent;
    var bitan = AP.bitangent;
    if (mirrored != 0u) {
        tang.x = -tang.x;
        bitan.x = -bitan.x;
    }
    let half_d = 0.5 / max(AP.inv_diameter, 1e-12);
    let depth = dot(rel, cross(tang, bitan));
    if (abs(depth) > half_d) {
        return vec4<f32>(0.0);
    }
    let W = f32(AP.tex_w);
    let H = f32(AP.tex_h);
    let longest = max(W, H);
    let u = dot(rel, tang) * AP.inv_diameter * (longest / W) + 0.5;
    let v = dot(rel, bitan) * AP.inv_diameter * (longest / H) + 0.5;
    if (u < 0.0 || u > 1.0 || v < 0.0 || v > 1.0) {
        return vec4<f32>(0.0);
    }
    let c = decal_bilinear(u, v);
    let rgb = c.rgb / max(c.a, 1.0 / 255.0);
    return vec4<f32>(min(rgb, vec3<f32>(1.0)), alpha_bilinear(u, v));
}

fn brush_falloff(dist : f32, radius : f32) -> f32 {
    let t = dist / radius;
    // 0 fades from the centre; the h^4 term steepens the top so max is a crisp core
    // out to 0.87 R with a short rim (a fully solid disc read as too hard by hand).
    let h4 = P.hardness * P.hardness * P.hardness * P.hardness;
    let inner = P.hardness * 0.56 + h4 * 0.31;
    if (t <= inner) {
        return 1.0;
    }
    var blend = (t - inner) / (1.0 - inner + 1e-6);
    blend = blend * blend * (3.0 - 2.0 * blend);
    return 1.0 - blend;
}

fn try_paint(v : u32, anchor : vec3<f32>, vp : vec3<f32>, mirrored : u32) {
    if (P.use_b != 0u && anchor.x * vp.x < 0.0) {
        return;
    }
    let dist = length(vp - anchor);
    if (dist >= P.world_radius) {
        return;
    }
    var w : f32;
    var col = P.paint_color;
    if (P.decal != 0u) {
        // No falloff: the decal's own edges are its edge.
        let s = decal_sample(vp - anchor, mirrored);
        w = s.a;
        col = s.rgb;
    } else {
        w = brush_falloff(dist, P.world_radius);
        w = w * sample_alpha(vp - anchor, mirrored);
    }
    if (w <= 0.0) {
        return;
    }

    w = w * (1.0 - clamp(mask_buf[v], 0.0, 1.0));   // mask shields paint
    if (w <= 0.0) {
        return;
    }

    let a = clamp(P.paint_strength * w, 0.0, 1.0);
    // Layer values are premultiplied RGBA8 (alpha = coverage), so painting is a plain
    // lerp of all four channels toward the premultiplied target: (colour, 1) paints,
    // (0, 0) erases. On an opaque layer alpha stays 1 and this is the old rgb lerp.
    let old_rgba = unpack4x8unorm(color_buf[v]);
    let target_c = vec4<f32>(col * P.paint_alpha, P.paint_alpha);
    let pk_rgba  = pack4x8unorm(mix(old_rgba, target_c, a));
    if (pk_rgba == color_buf[v]) {
        return;
    }

    color_buf[v] = pk_rgba;
    let idx = atomicAdd(&dirty[DR.base], 1u);
    // Bounds-checked: the region is sized from a running estimate, so an
    // unusually large dab can overrun it. The counter still counts, which is
    // how the CPU detects it and falls back — never silently truncate here.
    if (idx < DR.cap) {
        atomicStore(&dirty[DR.base + 1u + idx], v);
    }
}

@compute @workgroup_size(64)
fn main(@builtin(workgroup_id) wg : vec3<u32>,
        @builtin(local_invocation_id) lid : vec3<u32>,
        @builtin(num_workgroups) nwg : vec3<u32>) {
    // Dispatch culling: in block mode one workgroup owns one ACTIVE block, so the list
    // entry is the block index and the lane is the offset inside it. Entry 0 of the
    // list is the count, hence the +1.
    // Linear workgroup id: dispatch_1d and the 2D indirect args fold a long row into
    // rows, and the last row overshoots. In block mode the overshoot would read list
    // slots past the count (someone else's blocks), so stop at the count.
    let wgi = wg.x + wg.y * nwg.x;
    if (DR.block_mode == 1u && wgi >= block_list[0]) {
        return;
    }
    let v = select(wgi * 64u + lid.x,
                   block_list[1u + wgi] * 64u + lid.x,
                   DR.block_mode == 1u);
    if (v >= P.vertex_count) {
        return;
    }

    let vp = vec3<f32>(positions[v*3u], positions[v*3u+1u], positions[v*3u+2u]);

    try_paint(v, P.anchor_a, vp, 0u);
    if (P.use_b != 0u) {
        try_paint(v, P.anchor_b, vp, 1u);
    }
}
