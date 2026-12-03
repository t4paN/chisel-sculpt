// field_spmv.wgsl
// Lockstep with shaders/glsl/field_spmv.comp.
//
// Patch layout cross field (layout_gpu.cpp), the conjugate-gradient solve's matrix product: Ap = A p, one
// thread per face, (A p)_f = diag_f p_f - sum_k coef_{3f+k} p_{nbr_{3f+k}} (complex numbers as vec2), and
// each workgroup's share of Re(conj(p) . Ap) for field_sum.
//
// Bindings: 50 neighbour faces · 51 coefficients · 52 diagonal · 56 p · 57 Ap · 58 shares · 63 Params

struct Params { nf : u32, ng : u32, mode : u32, pad0 : u32 };

@group(0) @binding(50) var<storage, read>       nbr  : array<u32>;
@group(0) @binding(51) var<storage, read>       coef : array<vec2<f32>>;
@group(0) @binding(52) var<storage, read>       diag : array<f32>;
@group(0) @binding(56) var<storage, read>       p    : array<vec2<f32>>;
@group(0) @binding(57) var<storage, read_write> Ap   : array<vec2<f32>>;
@group(0) @binding(58) var<storage, read_write> part : array<f32>;
@group(0) @binding(63) var<uniform>             P    : Params;

var<workgroup> red : array<f32, 256>;

@compute @workgroup_size(256)
fn main(@builtin(local_invocation_id) lidv : vec3<u32>, @builtin(workgroup_id) wg : vec3<u32>,
        @builtin(num_workgroups) nwg : vec3<u32>) {
    let lid = lidv.x;
    let wgid = wg.x + wg.y * nwg.x;
    let f = wgid * 256u + lid;
    var t = 0.0;
    if (f < P.nf) {
        let pf = p[f];
        var s = diag[f] * pf;
        for (var k = 0u; k < 3u; k++) {
            let c = coef[3u * f + k];
            let q = p[nbr[3u * f + k]];
            s -= vec2<f32>(c.x * q.x - c.y * q.y, c.x * q.y + c.y * q.x);
        }
        Ap[f] = s;
        t = pf.x * s.x + pf.y * s.y;
    }
    // every thread reaches the barriers, the ones past the last face with 0
    red[lid] = t;
    workgroupBarrier();
    for (var w = 128u; w > 0u; w >>= 1u) {
        if (lid < w) { red[lid] += red[lid + w]; }
        workgroupBarrier();
    }
    if (lid == 0u && wgid < P.ng) { part[wgid] = red[0]; }
}
