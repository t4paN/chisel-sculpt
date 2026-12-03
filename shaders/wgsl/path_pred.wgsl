// path_pred.wgsl
// Lockstep with shaders/glsl/path_pred.comp.
//
// Patch layout loop searches (layout_gpu.cpp): the trace's shortest field loops, many searches at once. G packs
// the field graph (CSR starts, link ends, middle nodes, weights as float bits, blocked nodes as a bitset, link
// starts, each search's start node, its closing links); per search k and node v, dist[k * nn + v] holds float bits.
// After the searches settle: every (search, link) whose end's distance is exactly its start's + the link's weight
// (the same float sum the search made) offers itself as that node's way in; the lowest link id wins, so the
// answer doesn't depend on thread timing.
//
// Bindings: 40 graph · 41 dist · 42 predecessor links · 63 Params

struct Params {
    nn : u32, nl : u32, K : u32, cap : u32,
    off_start : u32, off_dst : u32, off_mid : u32, off_w : u32,
    off_blk : u32, off_src : u32, off_srcn : u32, off_cl : u32,
    maxlen : u32, delta : f32, mode : u32, pad0 : u32,
};

const NONE : u32 = 0xFFFFFFFFu;
const INF : u32 = 0x7F800000u;    // +inf as bits; distances are >= 0, so their bits order like the floats

@group(0) @binding(40) var<storage, read>       G    : array<u32>;
@group(0) @binding(41) var<storage, read>       dist : array<u32>;
@group(0) @binding(42) var<storage, read_write> pred : array<atomic<u32>>;
@group(0) @binding(63) var<uniform>             P    : Params;

fn blocked(v : u32) -> bool { return ((G[P.off_blk + (v >> 5u)] >> (v & 31u)) & 1u) != 0u; }

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3<u32>, @builtin(num_workgroups) nwg : vec3<u32>) {
    let total = nwg.x * 256u;
    let n = P.K * P.nl;
    for (var i = gid.x; i < n; i += total) {
        let k = i / P.nl;
        let e = i - k * P.nl;
        let v = G[P.off_dst + e];
        if (v == G[P.off_srcn + k]) { continue; }
        let dub = dist[k * P.nn + G[P.off_src + e]];
        if (dub >= INF) { continue; }
        if (blocked(v)) { continue; }
        let m = G[P.off_mid + e];
        if (m != NONE && blocked(m)) { continue; }
        let ndb = bitcast<u32>(bitcast<f32>(dub) + bitcast<f32>(G[P.off_w + e]));
        if (ndb == dist[k * P.nn + v]) { atomicMin(&pred[k * P.nn + v], e); }
    }
}
