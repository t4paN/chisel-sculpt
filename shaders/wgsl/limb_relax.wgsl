// limb_relax.wgsl
// Pass 2 of the limb brush, ping-ponged by the host.
// Feeds points from the dense base up the stretching shaft: a Laplacian over the captured
// set, mostly along the surface, where a vert's longer edges pull harder (the stretch is
// where the points are missing). The cap (weight 1) is left alone and keeps its own
// triangles, as does the rim. No pull toward the tip: favouring tipward neighbours has no resting point, every
// sweep packs the tip tighter until the shaft crumples. The host scales lambda by how far
// this dab travelled, so a still pen does nothing and the frame rate doesn't matter.
// Reads the src snapshot
// (BIND_LIMB_POS_SRC), writes the live positions; the host swaps the two each
// iteration. Dispatched over the whole vertex range — verts outside the captured set
// (w==0) pass through unchanged so both buffers stay valid for the next iteration's
// neighbour reads. See CONVENTIONS.md.
//
// Bindings mirror the ComputeBinding enum in include/compute.h:
//   29 pos src (read)    0 pos dst (read_write)   1 normals (read)   2 indices (read)
//   4 adj_offset (read)  5 adj_list (read)        9 weights (read)   12 mask (read)
//   63 params UBO (BIND_PARAMS)

struct Params {
    vertex_count : u32,    // 0
    lambda       : f32,    // 4
    round_off    : f32,    // 8   share of the off-surface part that is kept
    _pad0        : f32,    // 12
};

@group(0) @binding(29) var<storage, read>       src          : array<f32>;
@group(0) @binding(0)  var<storage, read_write> dst          : array<f32>;
@group(0) @binding(1)  var<storage, read>       normals      : array<f32>;
@group(0) @binding(2)  var<storage, read>       indices      : array<u32>;
@group(0) @binding(4)  var<storage, read>       adj_offset   : array<u32>;
@group(0) @binding(5)  var<storage, read>       adj_list     : array<u32>;
@group(0) @binding(9)  var<storage, read>       move_weights : array<vec2<f32>>;
@group(0) @binding(12) var<storage, read>       mask         : array<f32>;
@group(0) @binding(63) var<uniform>             P            : Params;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3<u32>,
        @builtin(num_workgroups)        nwg : vec3<u32>) {
    let v = gid.x + gid.y * nwg.x * 256u;   // linear id: gpu::dispatch_1d may fold the count into rows
    if (v >= P.vertex_count) {
        return;
    }

    let p = vec3<f32>(src[v*3u], src[v*3u+1u], src[v*3u+2u]);

    let w2 = move_weights[v];
    let w = max(w2.x, w2.y);
    if (w <= 0.0) {                       // outside the brush: pass through
        dst[v*3u] = p.x; dst[v*3u+1u] = p.y; dst[v*3u+2u] = p.z;
        return;
    }

    var sum   = vec3<f32>(0.0);   // neighbours, plain
    var sum_l = vec3<f32>(0.0);   // neighbours, weighted by edge length
    var len = 0.0;
    var cnt = 0.0;
    let start = adj_offset[v];
    let end   = adj_offset[v + 1u];
    for (var j = start; j < end; j = j + 1u) {
        let t = adj_list[j];
        for (var k = 0u; k < 3u; k = k + 1u) {
            let i = indices[t*3u + k];
            if (i == v) { continue; }
            let q = vec3<f32>(src[i*3u], src[i*3u+1u], src[i*3u+2u]);
            let l = distance(q, p);
            sum = sum + q; sum_l = sum_l + q * l; len = len + l; cnt = cnt + 1.0;
        }
    }
    if (len <= 1e-12) {
        dst[v*3u] = p.x; dst[v*3u+1u] = p.y; dst[v*3u+2u] = p.z;
        return;
    }

    // Weight per neighbour = 1 + its edge / the ring's mean edge; those add up to 2 * cnt.
    var delta = (sum / cnt + sum_l / len) * 0.5 - p;
    // Strip most of the normal component: a full Laplacian would shrink the form. The share
    // that stays rounds off the creases a tight bend presses into the inside of the turn.
    var n = vec3<f32>(normals[v*3u], normals[v*3u+1u], normals[v*3u+2u]);
    let nl = length(n);
    if (nl > 1e-8) {
        n = n / nl;
        delta = delta - n * dot(delta, n) * (1.0 - P.round_off);
    }

    let mscale = 1.0 - mask[v];
    var shaft = 1.0 - smoothstep(0.8, 1.0, w);            // off on the cap
    if (w < 0.5) { shaft = 4.0 * w * (1.0 - w); }         // fading in from the rim
    let np = p + P.lambda * shaft * mscale * delta;
    dst[v*3u] = np.x; dst[v*3u+1u] = np.y; dst[v*3u+2u] = np.z;
}
