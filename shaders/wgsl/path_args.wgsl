// path_args.wgsl
// Lockstep with shaders/glsl/path_args.comp.
//
// Patch layout loop searches (layout_gpu.cpp): the trace's shortest field loops, many searches at once. G packs
// the field graph (CSR starts, link ends, middle nodes, weights as float bits, blocked nodes as a bitset, link
// starts, each search's start node, its closing links); per search k and node v, dist[k * nn + v] holds float bits.
// Between rounds, one thread: the list just filled becomes the current one (piles swap), its size sizes the next
// round's dispatch (args, read by dispatch_indirect: no trip to the CPU), and the threshold moves to the nearest
// entry on it + delta, so the search runs nearest-first in delta-wide bands like Dijkstra in steps.
//
// Bindings: 44 state · 45 dispatch args · 63 Params

struct Params {
    nn : u32, nl : u32, K : u32, cap : u32,
    off_start : u32, off_dst : u32, off_mid : u32, off_w : u32,
    off_blk : u32, off_src : u32, off_srcn : u32, off_cl : u32,
    maxlen : u32, delta : f32, mode : u32, pad0 : u32,
};

const NONE : u32 = 0xFFFFFFFFu;
const INF : u32 = 0x7F800000u;    // +inf as bits; distances are >= 0, so their bits order like the floats

@group(0) @binding(44) var<storage, read_write> st   : array<u32>;
@group(0) @binding(45) var<storage, read_write> args : array<u32>;
@group(0) @binding(63) var<uniform>             P    : Params;

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) gid : vec3<u32>) {
    if (gid.x != 0u) { return; }
    let n = min(st[3], P.cap);
    let b = st[0];
    st[0] = st[2];
    st[2] = b;
    st[1] = n;
    st[3] = 0u;
    st[4] = st[4] + 1u;
    let mp = st[7];
    if (mp != INF) { st[6] = bitcast<u32>(bitcast<f32>(mp) + P.delta); }
    st[7] = INF;
    args[0] = min((n + 255u) / 256u, 65535u);
    args[1] = 1u;
    args[2] = 1u;
}
