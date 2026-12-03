// count_charges.wgsl
// Lockstep with shaders/glsl/count_charges.comp.
//
// Patch layout row counts (layout_gpu.cpp): one Bellman-Ford round over the charge nodes (3-/5-sided
// patches or mirror orbits; wires are the edges). One invocation per (source, node): pull the cheapest
// way in over the node's adjacency, keep it if it beats what the node has. The CPU repeats the round
// until the flag stays 0.
//
// Bindings: 40 problem (u32) · 45 wire prices · 46 dist · 47 pred · 48 changed flag · 63 Params

struct Params {
    na : u32, ng : u32, nw : u32, no : u32,
    nrep : u32, mode : u32, moves : u32, seed : u32,
    Q : f32, Pspk : f32, ratio : f32, Lp : f32,
    worm_p : f32, tscale : f32, off_adj_own : u32, off_w_touch : u32,
    off_arc_ng : u32, off_arc_side : u32, off_ng_side : u32, off_ng_arcs : u32,
    off_w_off : u32, off_w_ent : u32, off_w_ng_off : u32, off_w_ng : u32,
    off_w_uv : u32, off_adj_off : u32, off_adj : u32, worm_max : u32,
    flags : u32, kbits : u32, lo_hard : u32, lin : u32,
    nsrc : u32, nnode : u32, node_t : u32, maxdeg : u32,
    pair_p : f32, pair_w : f32, pad_p0 : u32, pad_p1 : u32,   // a 4-sided candidate's 3/5 pair: price, + per cell
};

@group(0) @binding(40) var<storage, read>       pi    : array<u32>;
@group(0) @binding(45) var<storage, read>       wcost : array<f32>;
@group(0) @binding(46) var<storage, read_write> dist  : array<f32>;
@group(0) @binding(47) var<storage, read_write> pred  : array<u32>;   // v's adjacency entry the best path came in by
@group(0) @binding(48) var<storage, read_write> flag  : array<u32>;
@group(0) @binding(63) var<uniform>             P     : Params;

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) gid : vec3<u32>, @builtin(num_workgroups) nwg : vec3<u32>) {
    let id = gid.x + gid.y * nwg.x * 64u;
    if (id >= P.nsrc * P.nnode) { return; }
    let c = id / P.nnode;
    let v = id % P.nnode;
    var d = dist[id];
    var pj = 0xFFFFFFFFu;
    let a0 = pi[P.off_adj_off + v];
    let a1 = pi[P.off_adj_off + v + 1u];
    for (var j = a0; j < a1; j++) {
        let w = pi[P.off_adj + 2u * j];
        let u = pi[P.off_adj + 2u * j + 1u];
        let du = dist[c * P.nnode + u] + wcost[w];
        let better = du < d - 1e-4;
        if (better) { d = du; pj = j; }
    }
    if (pj != 0xFFFFFFFFu) {
        dist[id] = d;
        pred[id] = pj;
        flag[0] = 1u;
    }
}
