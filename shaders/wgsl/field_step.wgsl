// field_step.wgsl
// Lockstep with shaders/glsl/field_step.comp.
//
// Patch layout cross field (layout_gpu.cpp), the conjugate-gradient step: x += al p, r -= al Ap, z = r / diag
// (Jacobi), al from field_sum; each workgroup's share of |r|^2 and Re(conj(r) . z). With al = 0 it is the
// solve's first z.
//
// Bindings: 52 diagonal · 53 x · 54 r · 55 z · 56 p · 57 Ap · 58 shares · 59 scalars · 63 Params

struct Params { nf : u32, ng : u32, mode : u32, pad0 : u32 };

@group(0) @binding(52) var<storage, read>       diag : array<f32>;
@group(0) @binding(53) var<storage, read_write> x    : array<vec2<f32>>;
@group(0) @binding(54) var<storage, read_write> r    : array<vec2<f32>>;
@group(0) @binding(55) var<storage, read_write> z    : array<vec2<f32>>;
@group(0) @binding(56) var<storage, read>       p    : array<vec2<f32>>;
@group(0) @binding(57) var<storage, read>       Ap   : array<vec2<f32>>;
@group(0) @binding(58) var<storage, read_write> part : array<f32>;
@group(0) @binding(59) var<storage, read>       sc   : array<f32>;     // rz, al, be, rr, pAp
@group(0) @binding(63) var<uniform>             P    : Params;

var<workgroup> red1 : array<f32, 256>;
var<workgroup> red2 : array<f32, 256>;

@compute @workgroup_size(256)
fn main(@builtin(local_invocation_id) lidv : vec3<u32>, @builtin(workgroup_id) wg : vec3<u32>,
        @builtin(num_workgroups) nwg : vec3<u32>) {
    let lid = lidv.x;
    let wgid = wg.x + wg.y * nwg.x;
    let f = wgid * 256u + lid;
    var t1 = 0.0;
    var t2 = 0.0;
    if (f < P.nf) {
        let al = sc[1];
        x[f] += al * p[f];
        let rr = r[f] - al * Ap[f];
        r[f] = rr;
        let zz = rr / diag[f];
        z[f] = zz;
        t1 = rr.x * rr.x + rr.y * rr.y;
        t2 = rr.x * zz.x + rr.y * zz.y;
    }
    red1[lid] = t1;
    red2[lid] = t2;
    workgroupBarrier();
    for (var w = 128u; w > 0u; w >>= 1u) {
        if (lid < w) {
            red1[lid] += red1[lid + w];
            red2[lid] += red2[lid + w];
        }
        workgroupBarrier();
    }
    if (lid == 0u && wgid < P.ng) {
        part[2u * wgid] = red1[0];
        part[2u * wgid + 1u] = red2[0];
    }
}
