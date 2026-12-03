// fill_relax.wgsl
// Lockstep with shaders/glsl/fill_relax.comp.
//
// Patch layout fill (layout_gpu.cpp relax(), the rounds of fill() in patch_layout.cpp): the quads' points evened
// out on the sculpt. A point is a spot on it (face + barycentric weights) and its position; it moves by walking
// straight across each triangle, unfolded over every edge it crosses, so it can't leave the surface or jump a
// gap to a nearer wall (a pocket's walls are nearer to its rim than its floor is). One round, three dispatches:
//   mode 0  per quad: its centre and area (Q)
//   mode 1  per point: a free one goes step of the way to its neighbours' mean (area_w of that toward its quads'
//           area-weighted centres), flat to its face, walked; the rest pass through. Pin -> Pout
//   mode 2  per mirror pair, run by its lower index: both meet halfway, the second takes the first's exact mirror
//           spot (walked there if the faces don't pair up); a point with no twin passes through. Pin -> Pout
// Points: two vec4<u32> each, (x, y, z as float bits, face) and (w0, w1, w2 as float bits, 0): a face index kept
// as float bits would be a denormal, which a GPU may flush to zero.
// The walk works relative to the face's first corner, so a move far smaller than the model keeps its digits.
//
// Bindings: 40 sculpt floats · 41 sculpt ints · 42 point graph · 43 points in · 44 points out · 45 quads · 63 Params

struct Params {
    nx : u32, nq : u32, mode : u32, flags : u32,           // flags: 1 = exact mirror twins on the sculpt
    off_fn : u32, off_fadj : u32, off_tw : u32, off_ftw : u32,
    off_nb : u32, off_vqo : u32, off_vq : u32, off_q : u32,
    off_flag : u32, off_twin : u32, pad0 : u32, pad1 : u32,
    area_w : f32, stepw : f32, pad2 : f32, pad3 : f32,
};

const NONE : u32 = 0xFFFFFFFFu;

@group(0) @binding(40) var<storage, read>       Sf   : array<f32>;        // corners xyz | face normals
@group(0) @binding(41) var<storage, read>       Si   : array<u32>;        // triangles | across | corner twin | face twin
@group(0) @binding(42) var<storage, read>       G    : array<u32>;        // nb_off | nb | vq_off | vq | quads | free | twin
@group(0) @binding(43) var<storage, read>       Pin  : array<vec4<u32>>;
@group(0) @binding(44) var<storage, read_write> Pout : array<vec4<u32>>;
@group(0) @binding(45) var<storage, read_write> Q    : array<vec4<f32>>;  // centre xyz, area
@group(0) @binding(63) var<uniform>             P    : Params;

struct Spot { f : u32, b : vec3<f32> };

fn vtx(i : u32) -> vec3<f32> { return vec3<f32>(Sf[3u * i], Sf[3u * i + 1u], Sf[3u * i + 2u]); }
fn fnorm(f : u32) -> vec3<f32> {
    let o = P.off_fn + 3u * f;
    return vec3<f32>(Sf[o], Sf[o + 1u], Sf[o + 2u]);
}
fn corner(f : u32, k : u32) -> u32 { return Si[3u * f + k]; }
fn mirror3(v : vec3<f32>) -> vec3<f32> { return vec3<f32>(-v.x, v.y, v.z); }

fn pos_of(i : u32) -> vec3<f32> { return bitcast<vec3<f32>>(Pin[2u * i].xyz); }
fn spot_of(i : u32) -> Spot {
    var p : Spot;
    p.f = Pin[2u * i].w;
    p.b = bitcast<vec3<f32>>(Pin[2u * i + 1u].xyz);
    return p;
}
fn spot_pos(p : Spot) -> vec3<f32> {
    return vtx(corner(p.f, 0u)) * p.b.x + vtx(corner(p.f, 1u)) * p.b.y + vtx(corner(p.f, 2u)) * p.b.z;
}
fn put(i : u32, p : Spot) {
    Pout[2u * i] = vec4<u32>(bitcast<vec3<u32>>(spot_pos(p)), p.f);
    Pout[2u * i + 1u] = vec4<u32>(bitcast<vec3<u32>>(p.b), 0u);
}
fn pass_on(i : u32) {
    Pout[2u * i] = Pin[2u * i];
    Pout[2u * i + 1u] = Pin[2u * i + 1u];
}

fn clamp_bary(b : vec3<f32>) -> vec3<f32> {
    let c = max(b, vec3<f32>(0.0));
    let s = c.x + c.y + c.z;
    if (s > 0.0) { return c / s; }
    return vec3<f32>(1.0, 0.0, 0.0);
}

// weights of (spot b + d) in face f, d taken into its plane
fn bary_move(f : u32, b : vec3<f32>, d : vec3<f32>) -> vec3<f32> {
    let a = vtx(corner(f, 0u));
    let e0 = vtx(corner(f, 1u)) - a;
    let e1 = vtx(corner(f, 2u)) - a;
    let n = cross(e0, e1);
    let den = dot(n, n);
    if (!(den > 0.0)) { return vec3<f32>(1.0, 0.0, 0.0); }
    let v = e0 * b.y + e1 * b.z + d;
    let w1 = dot(cross(v, e1), n) / den;
    let w2 = dot(cross(e0, v), n) / den;
    return vec3<f32>(1.0 - w1 - w2, w1, w2);
}

fn unit_perp(w : vec3<f32>, eh : vec3<f32>) -> vec3<f32> {
    let u = w - eh * dot(w, eh);
    return u * (1.0 / (length(u) + 1e-30));
}

// p moved by d along the sculpt (Surf::walk in patch_layout.cpp)
fn walk(p0 : Spot, d0 : vec3<f32>) -> Spot {
    var p = p0;
    let n0 = fnorm(p.f);
    var d = d0 - n0 * dot(d0, n0);
    var came = 3u;                                    // corner opposite the edge we came in over (3: none)
    for (var it = 0u; it < 256u; it++) {
        var q = bary_move(p.f, p.b, d);
        if (came < 3u) {
            if (q[came] < 0.0) {                      // running along the entry edge: rounding, not a way back
                q[came] = 0.0;
                let s = q.x + q.y + q.z;
                if (s > 0.0) { q = q / s; }
            }
        }
        if (q.x >= 0.0 && q.y >= 0.0 && q.z >= 0.0) {
            p.b = q;
            return p;
        }
        var k = 0u;                                   // first weight to reach 0: leave over the edge opposite it
        var tmin = 3.0e38;
        var bb = p.b;
        for (var i = 0u; i < 3u; i++) {
            let qi = q[i];
            if (qi < 0.0) {
                let tt = bb[i] / (bb[i] - qi);
                if (tt < tmin) {
                    tmin = tt;
                    k = i;
                }
            }
        }
        tmin = clamp(tmin, 0.0, 1.0);
        var e = bb + (q - bb) * tmin;
        e[k] = 0.0;
        e = clamp_bary(e);
        let g = Si[P.off_fadj + 3u * p.f + k];
        if (g == NONE) {                              // open border: stop on it
            p.b = e;
            return p;
        }
        let a = corner(p.f, (k + 1u) % 3u);
        let c = corner(p.f, (k + 2u) % 3u);
        let r = d * (1.0 - tmin);
        let va = vtx(a);
        let eh = unit_perp(vtx(c) - va, vec3<f32>(0.0));
        let out_f = unit_perp(va - vtx(corner(p.f, k)), eh);
        var ia = 3u;
        var ic = 3u;
        var io = 3u;
        for (var j = 0u; j < 3u; j++) {
            let m = corner(g, j);
            if (m == a) { ia = j; } else if (m == c) { ic = j; } else { io = j; }
        }
        if (ia == 3u || ic == 3u || io == 3u) {
            p.b = e;
            return p;
        }
        let in_g = unit_perp(vtx(corner(g, io)) - va, eh);
        d = eh * dot(r, eh) + in_g * dot(r, out_f);
        var nb = vec3<f32>(0.0);
        nb[ia] = e[(k + 1u) % 3u];
        nb[ic] = e[(k + 2u) % 3u];
        p.f = g;
        p.b = nb;
        came = io;
    }
    p.b = clamp_bary(p.b);
    return p;
}

// the same spot on the other half (face NONE: the faces don't pair up)
fn mirror_spot(p : Spot) -> Spot {
    var o : Spot;
    o.f = NONE;
    o.b = vec3<f32>(0.0);
    if ((P.flags & 1u) == 0u) { return o; }
    let g = Si[P.off_ftw + p.f];
    if (g == NONE) { return o; }
    var hit = 0u;
    var b = vec3<f32>(0.0);
    var pb = p.b;
    for (var k = 0u; k < 3u; k++) {
        let m = Si[P.off_tw + corner(p.f, k)];
        for (var j = 0u; j < 3u; j++) {
            if (corner(g, j) == m) {
                b[j] = pb[k];
                hit = hit | (1u << j);
            }
        }
    }
    if (hit != 7u) { return o; }
    o.f = g;
    o.b = b;
    return o;
}

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) gid : vec3<u32>, @builtin(num_workgroups) nwg : vec3<u32>) {
    let i = gid.x + gid.y * nwg.x * 64u;
    if (P.mode == 0u) {
        if (i >= P.nq) { return; }
        let o = P.off_q + 4u * i;
        let a = pos_of(G[o]);
        let b = pos_of(G[o + 1u]);
        let c = pos_of(G[o + 2u]);
        let d = pos_of(G[o + 3u]);
        let area = 0.5 * (length(cross(b - a, c - a)) + length(cross(c - a, d - a)));
        Q[i] = vec4<f32>((a + b + c + d) * 0.25, area);
        return;
    }
    if (i >= P.nx) { return; }
    if (P.mode == 1u) {
        if ((G[P.off_flag + i] & 1u) == 0u) {
            pass_on(i);
            return;
        }
        let x = pos_of(i);
        let p = spot_of(i);
        let n = fnorm(p.f);
        let s0 = G[i];
        let s1 = G[i + 1u];
        var s = vec3<f32>(0.0);
        for (var k = s0; k < s1; k++) { s += pos_of(G[P.off_nb + k]); }
        var mv = vec3<f32>(0.0);
        if (s1 > s0) { mv = s / f32(s1 - s0) - x; }
        if (P.area_w > 0.0) {
            var ws = vec3<f32>(0.0);
            var wa = 0.0;
            let q0 = G[P.off_vqo + i];
            let q1 = G[P.off_vqo + i + 1u];
            for (var k = q0; k < q1; k++) {
                let cq = Q[G[P.off_vq + k]];
                ws += cq.xyz * cq.w;
                wa += cq.w;
            }
            if (wa > 0.0) { mv = (1.0 - P.area_w) * mv + P.area_w * (ws / wa - x); }
        }
        mv = mv - n * dot(mv, n);
        put(i, walk(p, mv * P.stepw));
        return;
    }
    // mode 2: mirror twins meet halfway
    let j = G[P.off_twin + i];
    if (j == NONE) {
        pass_on(i);
        return;
    }
    if (j < i) { return; }                            // the pair's lower index writes both
    let yi = pos_of(i);
    let yj = pos_of(j);
    let avg = (yi + mirror3(yj)) * 0.5;
    let si = walk(spot_of(i), avg - yi);
    put(i, si);
    if (j == i) { return; }
    var pj = mirror_spot(si);
    if (pj.f == NONE) { pj = walk(spot_of(j), mirror3(spot_pos(si)) - yj); }
    put(j, pj);
}
