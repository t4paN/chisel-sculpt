// path_relax.wgsl
// Lockstep with shaders/glsl/path_relax.comp.
//
// Patch layout loop searches (layout_gpu.cpp): the trace's shortest field loops, many searches at once. G packs
// the field graph (CSR starts, link ends, middle nodes, weights as float bits, blocked nodes as a bitset, link
// starts, each search's start node, its closing links); per search k and node v, dist[k * nn + v] holds float bits.
// One round over the current work list (st[0] base, st[1] count, in front[]): an entry at or past its search's
// best loop is dropped; one at or past the threshold T waits (back on the list); the rest pass their distance on
// along every link. A node whose distance drops goes on the next list (st[2] base, st[3] count) once, by stamp.
// A link back into the search's start closes a loop: st[8 + k] keeps the cheapest. Distances only ever drop, so
// a stale read just costs a redundant round, never a wrong answer.
//
// Bindings: 40 graph · 41 dist · 42 queue stamps · 43 work lists (two piles) · 44 state · 63 Params

struct Params {
    nn : u32, nl : u32, K : u32, cap : u32,
    off_start : u32, off_dst : u32, off_mid : u32, off_w : u32,
    off_blk : u32, off_src : u32, off_srcn : u32, off_cl : u32,
    maxlen : u32, delta : f32, mode : u32, pad0 : u32,
};

const NONE : u32 = 0xFFFFFFFFu;
const INF : u32 = 0x7F800000u;    // +inf as bits; distances are >= 0, so their bits order like the floats

@group(0) @binding(40) var<storage, read>       G     : array<u32>;
@group(0) @binding(41) var<storage, read_write> dist  : array<atomic<u32>>;
@group(0) @binding(42) var<storage, read_write> inq   : array<atomic<u32>>;
@group(0) @binding(43) var<storage, read_write> front : array<u32>;
@group(0) @binding(44) var<storage, read_write> st    : array<atomic<u32>>;
@group(0) @binding(63) var<uniform>             P     : Params;

// Each thread gathers its pushes (a node's links + itself, <= 16; layout_gpu.cpp checks the out-degree), the
// workgroup sums them in workgroup memory, and ONE atomic per workgroup reserves their slots: one global counter
// bumped by every push serialised the whole round (4 ms a round on the chameleon, 2026-12-03).
const MAXP : u32 = 16u;
var<workgroup> s_cnt : atomic<u32>;
var<workgroup> s_min : atomic<u32>;
var<workgroup> s_base : u32;
var<workgroup> s_n : u32;

fn blocked(v : u32) -> bool { return ((G[P.off_blk + (v >> 5u)] >> (v & 31u)) & 1u) != 0u; }

@compute @workgroup_size(256)
fn main(@builtin(local_invocation_id) lidv : vec3<u32>, @builtin(workgroup_id) wg : vec3<u32>,
        @builtin(num_workgroups) nwg : vec3<u32>) {
    let lid = lidv.x;
    let total = nwg.x * 256u;
    if (lid == 0u) { s_n = atomicLoad(&st[1]); }
    let n = workgroupUniformLoad(&s_n);
    let base = atomicLoad(&st[0]);
    let nb = atomicLoad(&st[2]);
    let stamp = atomicLoad(&st[4]) + 1u;
    let T = bitcast<f32>(atomicLoad(&st[6]));
    for (var i0 = wg.x * 256u; i0 < n; i0 += total) {
        if (lid == 0u) { atomicStore(&s_cnt, 0u); atomicStore(&s_min, INF); }
        workgroupBarrier();
        var pl : array<u32, 16>;
        var np = 0u;
        var mymin = INF;
        let i = i0 + lid;
        if (i < n) {
            let id = front[base + i];
            let k = id / P.nn;
            let u = id - k * P.nn;
            let dub = atomicLoad(&dist[id]);
            if (dub < atomicLoad(&st[8u + k])) {
                let du = bitcast<f32>(dub);
                if (du >= T) {
                    if (atomicExchange(&inq[id], stamp) != stamp) { pl[np] = id; np++; mymin = min(mymin, dub); }
                } else {
                    let s = G[P.off_srcn + k];
                    let e1 = G[P.off_start + u + 1u];
                    for (var e = G[P.off_start + u]; e < e1; e++) {
                        let v = G[P.off_dst + e];
                        if (blocked(v)) { continue; }
                        let m = G[P.off_mid + e];
                        if (m != NONE && blocked(m)) { continue; }
                        let ndb = bitcast<u32>(du + bitcast<f32>(G[P.off_w + e]));
                        if (v == s) { atomicMin(&st[8u + k], ndb); continue; }
                        if (ndb >= atomicLoad(&st[8u + k])) { continue; }
                        let vid = k * P.nn + v;
                        let old = atomicMin(&dist[vid], ndb);
                        let lower = ndb < old;
                        if (lower && np < MAXP) {
                            if (atomicExchange(&inq[vid], stamp) != stamp) { pl[np] = vid; np++; mymin = min(mymin, ndb); }
                        }
                    }
                }
            }
        }
        var off = 0u;
        if (np > 0u) { off = atomicAdd(&s_cnt, np); atomicMin(&s_min, mymin); }
        workgroupBarrier();
        if (lid == 0u) {
            let c = atomicLoad(&s_cnt);
            if (c > 0u) { s_base = atomicAdd(&st[3], c); atomicMin(&st[7], atomicLoad(&s_min)); }
        }
        workgroupBarrier();
        let sb = s_base;
        for (var j = 0u; j < np; j++) {
            let slot = sb + off + j;
            if (slot < P.cap) { front[nb + slot] = pl[j]; } else { atomicMax(&st[5], 1u); }
        }
        workgroupBarrier();
    }
}
