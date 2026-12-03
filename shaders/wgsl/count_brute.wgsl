// count_brute.wgsl
// Lockstep with shaders/glsl/count_brute.comp.
//
// Patch layout row counts (layout_gpu.cpp): the descent passes. Node t = a 3-/5-sided patch (or mirror orbit),
// one given or every one at once. Every closed chain of 2 or 3 wires out of t and back (t -> v1 -> t, t -> v1 -> v2
// -> t), each wire +1 or -1 cell, priced on one copy of the counts without changing it. One invocation per
// (first wire, second wire, their two signs); it tries every closing third wire itself. Out per invocation:
// the best price change and the chain (adjacency entries, top bit = +1), or +inf. One that lowers the price also
// goes on a short list (5 words: invocation, then its 4), so the CPU reads a few thousand of those instead of the
// whole table (12 MB a round on a 606k chameleon); only when the list overflows does it read the table.
//
// Bindings: 40 problem (u32) · 41 per arc target, weight · 42 the one answer · 49 out (4 words each) ·
// 50 the short list (count, reset to 0 before each dispatch; entries) · 63 Params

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

@group(0) @binding(40) var<storage, read>       pi   : array<u32>;
@group(0) @binding(41) var<storage, read>       pf   : array<f32>;
@group(0) @binding(42) var<storage, read_write> cnt  : array<i32>;    // the one answer, at 0
@group(0) @binding(49) var<storage, read_write> outb : array<u32>;
struct ListB { n : atomic<u32>, e : array<u32> };
@group(0) @binding(50) var<storage, read_write> lst  : ListB;
@group(0) @binding(63) var<uniform>             P    : Params;

const NONE : u32 = 0xFFFFFFFFu;
const KA : u32 = 256u;     // arcs one chain may touch
const KG : u32 = 24u;      // 3-/5-sided patches one chain may touch

var<private> la : array<u32, 256>;
var<private> ld : array<i32, 256>;
var<private> nl : u32;
var<private> lg : array<u32, 24>;
var<private> dS : array<i32, 120>;
var<private> ngt : u32;

// chords of d^2 through 0 1 2 3 5 8 13 20, slope 50 past 20: the HiGHS model's length price
fn pw(d : f32) -> f32 {
    if (d <= 1.0) { return d; }
    if (d <= 2.0) { return 1.0 + 3.0 * (d - 1.0); }
    if (d <= 3.0) { return 4.0 + 5.0 * (d - 2.0); }
    if (d <= 5.0) { return 9.0 + 8.0 * (d - 3.0); }
    if (d <= 8.0) { return 25.0 + 13.0 * (d - 5.0); }
    if (d <= 13.0) { return 64.0 + 21.0 * (d - 8.0); }
    if (d <= 20.0) { return 169.0 + 33.0 * (d - 13.0); }
    return 400.0 + 50.0 * (d - 20.0);
}

fn arc_cost(a : u32, n : i32) -> f32 {
    let d = abs(f32(n) - pf[2u * a]);
    var c = pf[2u * a + 1u] * d;
    if (P.lin == 0u) { c = pf[2u * a + 1u] * pw(d); }
    if (n < 1i) { c += P.Lp * f32(1i - n); }
    return c;
}

// adds sg x wire w to the chain's arc changes; false if the chain touches too many arcs
fn add_wire(w : u32, sg : i32) -> bool {
    let e0 = pi[P.off_w_off + w];
    let e1 = pi[P.off_w_off + w + 1u];
    for (var e = e0; e < e1; e++) {
        let a = pi[P.off_w_ent + 2u * e];
        let c = i32(pi[P.off_w_ent + 2u * e + 1u]);
        var i = 0u;
        for (; i < nl; i++) {
            if (la[i] == a) { break; }
        }
        if (i == nl) {
            if (nl >= KA) { return false; }
            la[nl] = a;
            ld[nl] = 0i;
            nl++;
        }
        ld[i] += sg * c;
    }
    return true;
}

// price of 3-/5-sided patch g with its side sums changed by dS[gi * 5 ..]
fn ng_pen2(g : u32, gi : u32, after : bool) -> f32 {
    let o = P.off_ng_side + g * 8u;
    let n = pi[o];
    var S = array<i32, 5>(0i, 0i, 0i, 0i, 0i);
    var sum = 0i;
    for (var i = 0u; i < n; i++) {
        let j0 = pi[o + 1u + i];
        let j1 = pi[o + 2u + i];
        var s = 0i;
        for (var j = j0; j < j1; j++) { s += cnt[pi[P.off_ng_arcs + j]]; }
        if (after) { s += dS[gi * 5u + i]; }
        S[i] = s;
        sum += s;
    }
    if (n == 4u) {          // a 3/5 pair candidate (count_swarm's ng_pen)
        let ad = abs(S[0] - S[2]) + abs(S[1] - S[3]);
        var pp = 0.0;
        if (ad > 0i) {
            let mn = min(min(S[0], S[1]), min(S[2], S[3]));
            pp = P.pair_p + P.pair_w * f32(ad) + P.Pspk * max(0.0, f32(ad + 1i - mn));
        }
        if ((sum & 1i) != 0i) { pp += P.Q; }
        return pp;
    }
    let th = 0.5 * f32(sum);
    var lo = 1e30;
    var hi = -1e30;
    for (var k = 0u; k < n; k++) {
        var sp = th - f32(S[k]);
        if (n == 5u) { sp = th - f32(S[(k + 2u) % 5u]) - f32(S[(k + 3u) % 5u]); }
        lo = min(lo, sp);
        hi = max(hi, sp);
    }
    var pen = P.Pspk * (max(0.0, 1.0 - lo) + max(0.0, hi - P.ratio * max(lo, 1.0)));
    if ((sum & 1i) != 0i) { pen += P.Q; }
    return pen;
}

struct Chain { ok : bool, v : f32 };

// the chain's price change; ok = false if an arc would drop below 1 or it touches too much
fn eval_chain() -> Chain {
    var r : Chain;
    r.ok = false;
    r.v = 0.0;
    var da = 0.0;
    ngt = 0u;
    for (var i = 0u; i < nl; i++) {
        if (ld[i] == 0i) { continue; }
        let a = la[i];
        let n0 = cnt[a];
        let n1 = n0 + ld[i];
        if (n1 < 1i) { return r; }
        da += arc_cost(a, n1) - arc_cost(a, n0);
        for (var k = 0u; k < 2u; k++) {
            let g = pi[P.off_arc_ng + 2u * a + k];
            if (g == NONE) { continue; }
            var gi = 0u;
            for (; gi < ngt; gi++) {
                if (lg[gi] == g) { break; }
            }
            if (gi == ngt) {
                if (ngt >= KG) { return r; }
                lg[ngt] = g;
                for (var q = 0u; q < 5u; q++) { dS[ngt * 5u + q] = 0i; }
                ngt++;
            }
            let si = gi * 5u + pi[P.off_arc_side + 2u * a + k];
            dS[si] += ld[i];
        }
    }
    var dp = 0.0;
    for (var gi = 0u; gi < ngt; gi++) { dp += ng_pen2(lg[gi], gi, true) - ng_pen2(lg[gi], gi, false); }
    r.ok = true;
    r.v = da + dp;
    return r;
}

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) gid : vec3<u32>, @builtin(num_workgroups) nwg : vec3<u32>) {
    let id = gid.x + gid.y * nwg.x * 64u;
    let per = P.maxdeg * 4u;
    var t = P.node_t;
    var j1 = 0u;
    if (t != NONE) {                          // one node's chains
        let t0 = pi[P.off_adj_off + t];
        let t1 = pi[P.off_adj_off + t + 1u];
        if (id >= (t1 - t0) * per) { return; }
        j1 = t0 + id / per;
    } else {                                  // every node's: nsrc = adjacency entries
        if (id >= P.nsrc * per) { return; }
        j1 = id / per;
        t = pi[P.off_adj_own + j1];
    }
    outb[id * 4u] = bitcast<u32>(1e30f);
    outb[id * 4u + 1u] = NONE;
    outb[id * 4u + 2u] = NONE;
    outb[id * 4u + 3u] = NONE;
    let rem = id % per;
    let i2 = rem / 4u;
    let sb = rem % 4u;
    let w1 = pi[P.off_adj + 2u * j1];
    let v1 = pi[P.off_adj + 2u * j1 + 1u];
    let b0 = pi[P.off_adj_off + v1];
    let b1 = pi[P.off_adj_off + v1 + 1u];
    if (i2 >= b1 - b0) { return; }
    let j2 = b0 + i2;
    let w2 = pi[P.off_adj + 2u * j2];
    let v2 = pi[P.off_adj + 2u * j2 + 1u];
    let up1 = (sb & 1u) != 0u;
    let up2 = (sb & 2u) != 0u;
    let s1 = select(-1i, 1i, up1);
    let s2 = select(-1i, 1i, up2);
    var bestv = 1e30;
    var bj3 = NONE;
    if (v2 == t) {
        nl = 0u;
        if (add_wire(w1, s1) && add_wire(w2, s2)) {
            let ch = eval_chain();
            if (ch.ok && ch.v < bestv) { bestv = ch.v; bj3 = NONE; }
        }
    }
    let c0 = pi[P.off_adj_off + v2];
    let c1 = pi[P.off_adj_off + v2 + 1u];
    for (var j3 = c0; j3 < c1; j3++) {
        if (pi[P.off_adj + 2u * j3 + 1u] != t) { continue; }
        let w3 = pi[P.off_adj + 2u * j3];
        for (var s3 = -1i; s3 <= 1i; s3 += 2i) {
            nl = 0u;
            if (!add_wire(w1, s1) || !add_wire(w2, s2) || !add_wire(w3, s3)) { continue; }
            let ch = eval_chain();
            if (ch.ok && ch.v < bestv) {
                bestv = ch.v;
                var hb = 0u;
                if (s3 > 0i) { hb = 0x80000000u; }
                bj3 = j3 | hb;
            }
        }
    }
    if (bestv >= 1e29) { return; }
    var h1 = 0u;
    if (s1 > 0i) { h1 = 0x80000000u; }
    var h2 = 0u;
    if (s2 > 0i) { h2 = 0x80000000u; }
    let o1 = j1 | h1;
    let o2 = j2 | h2;
    outb[id * 4u] = bitcast<u32>(bestv);
    outb[id * 4u + 1u] = o1;
    outb[id * 4u + 2u] = o2;
    outb[id * 4u + 3u] = bj3;
    if (bestv < -1e-3) {                      // the CPU's test for "pays", in the same float
        let k = atomicAdd(&lst.n, 1u);
        if (5u * k + 5u <= arrayLength(&lst.e)) {
            lst.e[5u * k] = id;
            lst.e[5u * k + 1u] = bitcast<u32>(bestv);
            lst.e[5u * k + 2u] = o1;
            lst.e[5u * k + 3u] = o2;
            lst.e[5u * k + 4u] = bj3;
        }
    }
}
