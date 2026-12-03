// path_init.wgsl
// Lockstep with shaders/glsl/path_init.comp.
//
// Patch layout loop searches (layout_gpu.cpp): the trace's shortest field loops, many searches at once. G packs
// the field graph (CSR starts, link ends, middle nodes, weights as float bits, blocked nodes as a bitset, link
// starts, each search's start node, its closing links); per search k and node v, dist[k * nn + v] holds float bits.
// mode 0: dist = +inf but each search's start node (0), queue stamps 0. mode 1: predecessor links = none (in the
// stamps' buffer, done with by then).
//
// Bindings: 40 graph · 41 dist · 42 stamps / predecessors · 63 Params

struct Params {
    nn : u32, nl : u32, K : u32, cap : u32,
    off_start : u32, off_dst : u32, off_mid : u32, off_w : u32,
    off_blk : u32, off_src : u32, off_srcn : u32, off_cl : u32,
    maxlen : u32, delta : f32, mode : u32, pad0 : u32,
};

const NONE : u32 = 0xFFFFFFFFu;
const INF : u32 = 0x7F800000u;    // +inf as bits; distances are >= 0, so their bits order like the floats

@group(0) @binding(40) var<storage, read>       G    : array<u32>;
@group(0) @binding(41) var<storage, read_write> dist : array<u32>;
@group(0) @binding(42) var<storage, read_write> inq  : array<u32>;
@group(0) @binding(63) var<uniform>             P    : Params;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3<u32>, @builtin(num_workgroups) nwg : vec3<u32>) {
    let total = nwg.x * 256u;
    let n = P.K * P.nn;
    for (var i = gid.x; i < n; i += total) {
        if (P.mode == 0u) {
            let k = i / P.nn;
            var d = INF;
            if (i - k * P.nn == G[P.off_srcn + k]) { d = 0u; }
            dist[i] = d;
            inq[i] = 0u;
        } else {
            inq[i] = NONE;
        }
    }
}
