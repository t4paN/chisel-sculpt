// sdf_mc.wgsl — WGSL sibling of shaders/glsl/sdf_mc.comp. See CONVENTIONS.md.
// SDF voxel-merge Marching Cubes extractor (default). Two passes driven by
// u_count_only: pass 1 tallies tris (reserve once), pass 2 emits the 18-floats/tri
// soup guarded by u_cap. Shared edges canonicalized by global corner coords for a
// bit-identical shared vertex; output winding is the case table's, turned outward.
//
//   24 field (read)  25 mc_out (read_write)  26 mc_cnt (atomic)  27 tritable (read)  63 params

struct Params {
    u_origin     : vec3<f32>,  // 0
    u_voxel      : f32,        // 12
    u_R          : i32,        // 16
    u_cellCount  : u32,        // 20
    u_count_only : i32,        // 24
    u_cap        : u32,        // 28
    u_cellOffset : u32,        // 32  this slice's first cell
    _pad0        : u32,        // 36
    _pad1        : u32,        // 40
    _pad2        : u32,        // 44
};

@group(0) @binding(24) var<storage, read>       f   : array<f32>;
@group(0) @binding(25) var<storage, read_write> o   : array<f32>;   // 18 floats / tri
@group(0) @binding(26) var<storage, read_write> cnt : array<atomic<u32>>;
@group(0) @binding(27) var<storage, read>       tri : array<i32>;   // 256*16
@group(0) @binding(63) var<uniform>             P   : Params;

const CORNER = array<vec3<i32>, 8>(
    vec3<i32>(0,0,0), vec3<i32>(1,0,0), vec3<i32>(1,1,0), vec3<i32>(0,1,0),
    vec3<i32>(0,0,1), vec3<i32>(1,0,1), vec3<i32>(1,1,1), vec3<i32>(0,1,1));
const EDGE = array<vec2<i32>, 12>(
    vec2<i32>(0,1), vec2<i32>(1,2), vec2<i32>(2,3), vec2<i32>(3,0),
    vec2<i32>(4,5), vec2<i32>(5,6), vec2<i32>(6,7), vec2<i32>(7,4),
    vec2<i32>(0,4), vec2<i32>(1,5), vec2<i32>(2,6), vec2<i32>(3,7));

fn fld(cc : vec3<i32>, R1 : i32) -> f32 {
    let c = clamp(cc, vec3<i32>(0), vec3<i32>(P.u_R));
    return f[c.x + R1*(c.y + R1*c.z)];
}
fn grad(c : vec3<i32>, R1 : i32) -> vec3<f32> {
    return vec3<f32>(fld(c+vec3<i32>(1,0,0),R1) - fld(c-vec3<i32>(1,0,0),R1),
                     fld(c+vec3<i32>(0,1,0),R1) - fld(c-vec3<i32>(0,1,0),R1),
                     fld(c+vec3<i32>(0,0,1),R1) - fld(c-vec3<i32>(0,0,1),R1));
}

@compute @workgroup_size(64)
fn main(@builtin(global_invocation_id) gid : vec3<u32>,
        @builtin(num_workgroups)        nwg : vec3<u32>) {
    let cell = gid.x + gid.y * nwg.x * 64u + P.u_cellOffset;
    if (cell >= P.u_cellCount) { return; }
    let R1 = P.u_R + 1;
    let cx =  i32(cell) % P.u_R;
    let cy = (i32(cell) / P.u_R) % P.u_R;
    let cz =  i32(cell) / (P.u_R*P.u_R);
    let base = vec3<i32>(cx, cy, cz);

    var val : array<f32, 8>;
    var cubeindex = 0;
    for (var s = 0; s < 8; s = s + 1) {
        let c = base + CORNER[s];
        val[s] = f[c.x + R1*(c.y + R1*c.z)];
        if (val[s] < 0.0) { cubeindex = cubeindex | (1 << u32(s)); }
    }
    if (cubeindex == 0 || cubeindex == 255) { return; }

    let row = cubeindex * 16;

    // Count pass: count fully determined by the case table; one atomic per active cell.
    if (P.u_count_only == 1) {
        var ntri = 0u;
        for (var i = 0; i < 15 && tri[row+i] != -1; i = i + 3) { ntri = ntri + 1u; }
        if (ntri > 0u) { atomicAdd(&cnt[0], ntri); }
        return;
    }

    var vpos : array<vec3<f32>, 12>;
    var vnrm : array<vec3<f32>, 12>;
    for (var e = 0; e < 12; e = e + 1) {
        let ai = EDGE[e].x; let bi = EDGE[e].y;
        var fa = val[ai]; var fb = val[bi];
        if ((fa < 0.0) == (fb < 0.0)) { continue; }   // edge not crossed
        var ca = base + CORNER[ai];
        var cb = base + CORNER[bi];
        // Canonicalize the edge by GLOBAL corner coords (bit-identical shared vertex).
        var swap = false;
        if (ca.x != cb.x)      { swap = ca.x > cb.x; }
        else if (ca.y != cb.y) { swap = ca.y > cb.y; }
        else                   { swap = ca.z > cb.z; }
        if (swap) {
            let tc = ca; ca = cb; cb = tc;
            let tf = fa; fa = fb; fb = tf;
        }
        // never exactly on a corner: a corner whose field is exactly 0 would put the vertex of every crossed
        // edge it ends on at the same point, the weld fuses them, and the tris between collapse (holes and
        // 3-face edges in big merges at R256-384, 2026-12-02). 0.1% of a voxel keeps them apart, unseen.
        let tt = clamp(fa / (fa - fb), 0.001, 0.999);
        vpos[e] = P.u_origin + P.u_voxel * (vec3<f32>(ca) + tt * vec3<f32>(cb - ca));
        let nn = mix(grad(ca, R1), grad(cb, R1), vec3<f32>(tt));
        if (dot(nn,nn) > 0.0) { vnrm[e] = normalize(nn); } else { vnrm[e] = vec3<f32>(0.0, 0.0, 1.0); }
    }

    for (var i = 0; i < 15 && tri[row+i] != -1; i = i + 3) {
        // The table winds every case the same way round, inward, and matches across cell faces, so
        // taking its corners in the order 0 2 1 makes one outward surface. Turning each tri by the
        // field gradient instead left some flipped against their neighbours where it is ambiguous
        // (a tip thinner than a voxel), and the edge flips after it spread that.
        let e0 = tri[row+i]; let e1 = tri[row+i+2]; let e2 = tri[row+i+1];
        let p0 = vpos[e0]; let p1 = vpos[e1]; let p2 = vpos[e2];
        let n0 = vnrm[e0]; let n1 = vnrm[e1]; let n2 = vnrm[e2];
        let slot = atomicAdd(&cnt[0], 1u);
        if (slot >= P.u_cap) { continue; }   // overflow guard (exact in practice)
        let b0 = slot * 18u;
        o[b0+0u]=p0.x;  o[b0+1u]=p0.y;  o[b0+2u]=p0.z;  o[b0+3u]=n0.x;  o[b0+4u]=n0.y;  o[b0+5u]=n0.z;
        o[b0+6u]=p1.x;  o[b0+7u]=p1.y;  o[b0+8u]=p1.z;  o[b0+9u]=n1.x;  o[b0+10u]=n1.y; o[b0+11u]=n1.z;
        o[b0+12u]=p2.x; o[b0+13u]=p2.y; o[b0+14u]=p2.z; o[b0+15u]=n2.x; o[b0+16u]=n2.y; o[b0+17u]=n2.z;
    }
}
