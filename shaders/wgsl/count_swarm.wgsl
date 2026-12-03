// count_swarm.wgsl
// Lockstep with shaders/glsl/count_swarm.comp.
//
// Patch layout row counts (layout_gpu.cpp). One invocation = one replica of the answer: P.moves Metropolis
// moves on its own copy of the counts, at its own temperature. A move adds or removes a "wire" (a run of
// quads from one 3-/5-sided patch to another, already mirror-merged), which keeps every 4-sided patch's
// facing sides equal; mode 1 also chains wires into a "worm" that closes on itself, so no 3-/5-sided
// patch's border turns odd. Price = arc lengths vs targets + odd borders (Q) + spoke-rule misses (Pspk).
// Each 3-/5-sided patch's side totals are kept per replica (ss), refilled from the counts each round and moved
// with each wire: re-adding them from the counts twice a move was most of a move's memory reads (2026-12-03).
//
// Bindings: 40 problem (u32) · 41 per arc target, weight · 42 counts (replica r at r * na) · 43 best
// counts · 44 replica state (16 words each) · 45 side totals (slot s of replica r at s * nrep + r) · 63 Params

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
@group(0) @binding(42) var<storage, read_write> cnt  : array<i32>;
@group(0) @binding(43) var<storage, read_write> best : array<i32>;
@group(0) @binding(44) var<storage, read_write> rep  : array<u32>;
@group(0) @binding(45) var<storage, read_write> ss   : array<i32>;
@group(0) @binding(63) var<uniform>             P    : Params;

const NONE : u32 = 0xFFFFFFFFu;

var<private> rs : u32;

fn rnd() -> u32 {
    rs = rs * 747796405u + 2891336453u;
    let w = ((rs >> ((rs >> 28u) + 4u)) ^ rs) * 277803737u;
    return (w >> 22u) ^ w;
}

fn rndf() -> f32 { return f32(rnd() >> 8u) * (1.0 / 16777216.0); }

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

struct NgPen { pen : f32, odd : u32, bad : u32 };

// 3-/5-sided patch g's side totals in the replica at base, from its counts, into ss (its slots: word 7 on)
fn fill_sides(g : u32, base : u32, r : u32) {
    let o = P.off_ng_side + g * 8u;
    let n = pi[o];
    let sl = pi[o + 7u];
    for (var i = 0u; i < n; i++) {
        let j0 = pi[o + 1u + i];
        let j1 = pi[o + 2u + i];
        var s = 0i;
        for (var j = j0; j < j1; j++) { s += cnt[base + pi[P.off_ng_arcs + j]]; }
        ss[(sl + i) * P.nrep + r] = s;
    }
}

// 3-/5-sided patch g in replica r: Q if its border is odd, + Pspk x how far its (half, when odd)
// spokes miss ">= 1 and within ratio"
fn ng_pen(g : u32, rr : u32) -> NgPen {
    let o = P.off_ng_side + g * 8u;
    let n = pi[o];
    let sl = pi[o + 7u];
    var S = array<i32, 5>(0i, 0i, 0i, 0i, 0i);
    var sum = 0i;
    for (var i = 0u; i < n; i++) {
        let s = ss[(sl + i) * P.nrep + rr];
        S[i] = s;
        sum += s;
    }
    var r : NgPen;
    r.odd = u32(sum & 1i);
    if (n == 4u) {          // a 3/5 pair candidate: facing sides may differ, at the pair's price; every side needs room
        let ad = abs(S[0] - S[2]) + abs(S[1] - S[3]);
        r.bad = 0u;
        r.pen = 0.0;
        if (ad > 0i) {
            let mn = min(min(S[0], S[1]), min(S[2], S[3]));
            let rm = max(0.0, f32(ad + 1i - mn));
            if (rm > 0.0) { r.bad = 1u; }
            r.pen = P.pair_p + P.pair_w * f32(ad) + P.Pspk * rm;
        }
        if (r.odd != 0u) { r.pen += P.Q; }
        return r;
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
    let miss = max(0.0, 1.0 - lo) + max(0.0, hi - P.ratio * max(lo, 1.0));
    r.bad = 0u;
    if (miss > 0.0) { r.bad = 1u; }
    r.pen = P.Pspk * miss;
    if (r.odd != 0u) { r.pen += P.Q; }
    return r;
}

// change in price, odd borders, spoke misses, arcs below 1; ok = false: refused, nothing changed
struct Delta { ok : bool, dE : f32, dO : i32, dB : i32, dL : i32 };

// adds sg x wire w to the replica's counts; refuses if an arc would drop below lo_hard
fn apply_wire(w : u32, sg : i32, base : u32, rr : u32) -> Delta {
    var r : Delta;
    r.ok = false; r.dE = 0.0; r.dO = 0i; r.dB = 0i; r.dL = 0i;
    let e0 = pi[P.off_w_off + w];
    let e1 = pi[P.off_w_off + w + 1u];
    for (var e = e0; e < e1; e++) {
        let a = pi[P.off_w_ent + 2u * e];
        let c = i32(pi[P.off_w_ent + 2u * e + 1u]);
        let n1 = cnt[base + a] + sg * c;
        let under = n1 < i32(P.lo_hard);
        if (under) { return r; }
    }
    let g0 = pi[P.off_w_ng_off + w];
    let g1 = pi[P.off_w_ng_off + w + 1u];
    var pb = 0.0;
    var ob = 0i;
    var bb = 0i;
    for (var j = g0; j < g1; j++) {
        let q = ng_pen(pi[P.off_w_ng + j], rr);
        pb += q.pen;
        ob += i32(q.odd);
        bb += i32(q.bad);
    }
    var da = 0.0;
    var dl = 0i;
    for (var e = e0; e < e1; e++) {
        let a = pi[P.off_w_ent + 2u * e];
        let c = i32(pi[P.off_w_ent + 2u * e + 1u]);
        let n0 = cnt[base + a];
        let n1 = n0 + sg * c;
        da += arc_cost(a, n1) - arc_cost(a, n0);
        let low1 = n1 < 1i;
        let low0 = n0 < 1i;
        dl += i32(low1) - i32(low0);
        cnt[base + a] = n1;
    }
    let t0 = pi[P.off_w_touch + w];
    let t1 = pi[P.off_w_touch + w + 1u];
    let tb = P.off_w_touch + P.nw + 1u;
    for (var t = t0; t < t1; t++) {
        let sl = pi[tb + 2u * t] * P.nrep + rr;
        ss[sl] = ss[sl] + sg * i32(pi[tb + 2u * t + 1u]);
    }
    var pa = 0.0;
    var oa = 0i;
    var ba = 0i;
    for (var j = g0; j < g1; j++) {
        let q = ng_pen(pi[P.off_w_ng + j], rr);
        pa += q.pen;
        oa += i32(q.odd);
        ba += i32(q.bad);
    }
    r.ok = true;
    r.dE = da + pa - pb;
    r.dO = oa - ob;
    r.dB = ba - bb;
    r.dL = dl;
    return r;
}

// takes back apply_wire(w, sg): the counts and side totals only, as the price change is already known
fn undo_wire(w : u32, sg : i32, base : u32, rr : u32) {
    let e0 = pi[P.off_w_off + w];
    let e1 = pi[P.off_w_off + w + 1u];
    for (var e = e0; e < e1; e++) {
        let a = base + pi[P.off_w_ent + 2u * e];
        cnt[a] = cnt[a] - sg * i32(pi[P.off_w_ent + 2u * e + 1u]);
    }
    let t0 = pi[P.off_w_touch + w];
    let t1 = pi[P.off_w_touch + w + 1u];
    let tb = P.off_w_touch + P.nw + 1u;
    for (var t = t0; t < t1; t++) {
        let sl = pi[tb + 2u * t] * P.nrep + rr;
        ss[sl] = ss[sl] - sg * i32(pi[tb + 2u * t + 1u]);
    }
}

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) gid : vec3<u32>, @builtin(num_workgroups) nwg : vec3<u32>) {
    let r = gid.x + gid.y * nwg.x * 64u;
    if (r >= P.nrep) { return; }
    let base = r * P.na;
    let rb = r * 16u;
    // price re-totalled every round: the prices may have changed since (grow ramps the spoke price up),
    // and float sums drift
    var E = 0.0;
    var nodd = 0i;
    var nbad = 0i;
    var nlow = 0i;
    for (var a = 0u; a < P.na; a++) {
        let n = cnt[base + a];
        E += arc_cost(a, n);
        let low = n < 1i;
        nlow += i32(low);
    }
    for (var g = 0u; g < P.ng; g++) {
        fill_sides(g, base, r);
        let q = ng_pen(g, r);
        E += q.pen;
        nodd += i32(q.odd);
        nbad += i32(q.bad);
    }
    var bestE = bitcast<f32>(rep[rb + 1u]);
    if ((P.flags & 4u) != 0u) { bestE = 3.0e38; rep[rb + 8u] = 0u; }     // best of this round only
    let T = max(bitcast<f32>(rep[rb + 2u]) * P.tscale, 1e-6);
    rs = rep[rb + 3u] ^ (P.seed * 2654435761u);
    var acc = rep[rb + 7u];
    for (var m = 0u; m < P.moves; m++) {
        var worm = false;
        if (P.mode == 1u) { worm = rndf() < P.worm_p; }
        if (!worm) {
            let w = rnd() % P.nw;
            var k = 1i;
            if (P.mode == 0u) {
                k = 1i << (rnd() % P.kbits);
            } else if (pi[P.off_w_uv + 2u * w] != NONE) {
                k = 2i;                          // a wire that flips borders moves by 2
            }
            var sg = k;
            if ((rnd() & 1u) != 0u) { sg = -k; }
            let d = apply_wire(w, sg, base, r);
            if (!d.ok) { continue; }
            var take = d.dE <= 0.0;
            if (!take) { take = rndf() < exp(-d.dE / T); }
            if (take) {
                E += d.dE; nodd += d.dO; nbad += d.dB; nlow += d.dL; acc++;
            } else {
                undo_wire(w, sg, base, r);
            }
        } else {
            let start = rnd() % P.no;
            var head = start;
            var lw : array<u32, 8>;
            var ls : array<i32, 8>;
            var nl = 0u;
            var tot = 0.0;
            var tO = 0i;
            var tB = 0i;
            var tL = 0i;
            var fail = false;
            let wmax = min(P.worm_max, 8u);
            for (var s = 0u; s < wmax; s++) {
                let a0 = pi[P.off_adj_off + head];
                let a1 = pi[P.off_adj_off + head + 1u];
                if (a1 == a0) { fail = true; break; }
                var j = a0 + rnd() % (a1 - a0);
                var home = false;
                if (s > 0u) { home = rndf() < 0.7; }   // step home when the head can
                if (home) {
                    var nm = 0u;
                    for (var q = a0; q < a1; q++) {
                        if (pi[P.off_adj + 2u * q + 1u] == start) { nm++; }
                    }
                    if (nm > 0u) {
                        var pick = rnd() % nm;
                        for (var q = a0; q < a1; q++) {
                            if (pi[P.off_adj + 2u * q + 1u] == start) {
                                if (pick == 0u) { j = q; break; }
                                pick--;
                            }
                        }
                    }
                }
                let w = pi[P.off_adj + 2u * j];
                let v = pi[P.off_adj + 2u * j + 1u];
                var sg = 1i;
                if ((rnd() & 1u) != 0u) { sg = -1i; }
                let d = apply_wire(w, sg, base, r);
                if (!d.ok) { fail = true; break; }
                lw[nl] = w;
                ls[nl] = sg;
                nl++;
                tot += d.dE; tO += d.dO; tB += d.dB; tL += d.dL;
                head = v;
                if (head == start) { break; }
            }
            let closed = head == start;
            let fewer_odd = tO < 0i;
            var ok = !fail && (closed || fewer_odd);
            if (ok) {
                var take = tot <= 0.0;
                if (!take) { take = rndf() < exp(-tot / T); }
                ok = take;
            }
            if (ok) {
                E += tot; nodd += tO; nbad += tB; nlow += tL; acc++;
            } else {
                for (var i = i32(nl) - 1i; i >= 0i; i--) { undo_wire(lw[i], ls[i], base, r); }
            }
        }
    }
    var feas = nlow == 0i;
    if ((P.flags & 1u) != 0u) { feas = feas && nodd == 0i; }
    if ((P.flags & 2u) != 0u) { feas = feas && nbad == 0i; }
    if (feas && E < bestE) {
        bestE = E;
        for (var a = 0u; a < P.na; a++) { best[base + a] = cnt[base + a]; }
        rep[rb + 8u] = 1u;
    }
    rep[rb] = bitcast<u32>(E);
    rep[rb + 1u] = bitcast<u32>(bestE);
    rep[rb + 3u] = rs;
    rep[rb + 4u] = u32(nodd);
    rep[rb + 5u] = u32(nbad);
    rep[rb + 6u] = u32(nlow);
    rep[rb + 7u] = acc;
}
