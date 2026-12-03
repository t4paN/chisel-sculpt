// path_walk.wgsl
// Lockstep with shaders/glsl/path_walk.comp.
//
// Patch layout loop searches (layout_gpu.cpp): the trace's shortest field loops, many searches at once. G packs
// the field graph (CSR starts, link ends, middle nodes, weights as float bits, blocked nodes as a bitset, link
// starts, each search's start node, its closing links); per search k and node v, dist[k * nn + v] holds float bits.
// One thread per search: the closing link that made its best loop (lowest id on a tie), then back along the
// predecessor links to the start. out[k * maxlen ..] = closing link, then the rest backwards;
// out[K * maxlen + k] = how many (0: no loop, or it didn't walk home).
//
// Bindings: 40 graph · 41 dist · 42 predecessor links · 44 state · 46 out · 63 Params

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
@group(0) @binding(42) var<storage, read>       pred : array<u32>;
@group(0) @binding(44) var<storage, read>       st   : array<u32>;
@group(0) @binding(46) var<storage, read_write> outb : array<u32>;
@group(0) @binding(63) var<uniform>             P    : Params;

fn blocked(v : u32) -> bool { return ((G[P.off_blk + (v >> 5u)] >> (v & 31u)) & 1u) != 0u; }

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) gid : vec3<u32>) {
    let k = gid.x;
    if (k >= P.K) { return; }
    let ob = k * P.maxlen;
    let cp = P.K * P.maxlen + k;
    outb[cp] = 0u;
    let bb = st[8u + k];
    if (bb >= INF) { return; }
    let s = G[P.off_srcn + k];
    let c1 = G[P.off_cl + k + 1u];
    var bl = NONE;
    for (var j = G[P.off_cl + k]; j < c1; j++) {
        let e = G[P.off_cl + P.K + 1u + j];
        let m = G[P.off_mid + e];
        if (m != NONE && blocked(m)) { continue; }
        let dub = dist[k * P.nn + G[P.off_src + e]];
        if (dub >= INF) { continue; }
        let ndb = bitcast<u32>(bitcast<f32>(dub) + bitcast<f32>(G[P.off_w + e]));
        let lower = e < bl;
        if (ndb == bb && lower) { bl = e; }
    }
    if (bl == NONE) { return; }
    outb[ob] = bl;
    var n = 1u;
    var cur = G[P.off_src + bl];
    loop {
        if (cur == s || n >= P.maxlen) { break; }
        let e = pred[k * P.nn + cur];
        if (e == NONE) { return; }
        outb[ob + n] = e;
        n++;
        cur = G[P.off_src + e];
    }
    if (cur != s) { return; }
    outb[cp] = n;
}
