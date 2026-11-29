// smooth_owned.wgsl — WGSL sibling of shaders/glsl/smooth_owned.comp.
// Pre-pass of the smooth brush, run before each smooth_apply iteration: every touched
// vertex writes the surface it owns once, tagged with the dab, so apply reads its
// neighbours' instead of re-summing their 1-rings (see the GLSL file for the numbers).
// Untouched rim neighbours keep an older tag and apply sums those itself.
// 7 storage buffers (WebGPU baseline allows 8).

struct Params {
    vertex_count : u32,   // 0
    strength     : f32,   // 4
    owned_tag    : u32,   // 8   this dab's tag (never 0; 0 = never written)
    _pad1        : u32,   // 12
};

struct DirtyRegion {
    base       : u32,
    cap        : u32,
    block_mode : u32,   // 1 = dispatch is one workgroup per active block
    _p1        : u32,
};

@group(0) @binding(0)  var<storage, read>       positions  : array<f32>;
@group(0) @binding(2)  var<storage, read>       indices    : array<u32>;
@group(0) @binding(3)  var<storage, read>       accum      : array<u32>;
@group(0) @binding(4)  var<storage, read>       adj_offset : array<u32>;
@group(0) @binding(5)  var<storage, read>       adj_list   : array<u32>;
@group(0) @binding(45) var<storage, read>       block_list : array<u32>;
@group(0) @binding(53) var<storage, read_write> owned_buf  : array<vec2<u32>>;   // {bits(owned), tag}
@group(0) @binding(61) var<uniform>             DR         : DirtyRegion;
@group(0) @binding(63) var<uniform>             P          : Params;

fn pos3(i : u32) -> vec3<f32> {
    return vec3<f32>(positions[i * 3u], positions[i * 3u + 1u], positions[i * 3u + 2u]);
}

fn owned(u : u32) -> f32 {
    var s = 0.0;
    let b = adj_offset[u];
    let e = adj_offset[u + 1u];
    for (var j = b; j < e; j = j + 1u) {
        let t = adj_list[j];
        let p0 = pos3(indices[t * 3u]);
        let p1 = pos3(indices[t * 3u + 1u]);
        let p2 = pos3(indices[t * 3u + 2u]);
        s = s + length(cross(p1 - p0, p2 - p0));
    }
    return s;
}

@compute @workgroup_size(64)
fn main(@builtin(workgroup_id) wg : vec3<u32>,
        @builtin(local_invocation_id) lid : vec3<u32>,
        @builtin(num_workgroups) nwg : vec3<u32>) {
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

    // Masked vertices too: they don't move, but they are neighbours whose surface counts.
    let w = bitcast<f32>(accum[v * 4u + 3u]);
    if (w <= 0.0) {
        return;
    }

    owned_buf[v] = vec2<u32>(bitcast<u32>(owned(v)), P.owned_tag);
}
