// field_sum.wgsl
// Lockstep with shaders/glsl/field_sum.comp.
//
// Patch layout cross field (layout_gpu.cpp): adds up the workgroups' shares and does the conjugate-gradient
// scalar step on the GPU, so the CPU never waits on it. One workgroup. sc = rz, al, be, rr, pAp.
//   mode 0 (after field_spmv): pAp; al = rz / pAp
//   mode 1 (after field_step): rr = |r|^2; be = rz' / rz; rz = rz'
//   mode 2 (the first field_step, al = 0): rr; rz; be = 0
//
// Bindings: 58 shares · 59 scalars · 63 Params

struct Params { nf : u32, ng : u32, mode : u32, pad0 : u32 };

@group(0) @binding(58) var<storage, read>       part : array<f32>;
@group(0) @binding(59) var<storage, read_write> sc   : array<f32>;
@group(0) @binding(63) var<uniform>             P    : Params;

var<workgroup> red1 : array<f32, 256>;
var<workgroup> red2 : array<f32, 256>;

@compute @workgroup_size(256)
fn main(@builtin(local_invocation_id) lidv : vec3<u32>) {
    let lid = lidv.x;
    var t1 = 0.0;
    var t2 = 0.0;
    for (var i = lid; i < P.ng; i += 256u) {
        if (P.mode == 0u) {
            t1 += part[i];
        } else {
            t1 += part[2u * i];
            t2 += part[2u * i + 1u];
        }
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
    if (lid != 0u) { return; }
    let s1 = red1[0];
    let s2 = red2[0];
    if (P.mode == 0u) {
        sc[4] = s1;
        let nz = s1 != 0.0;
        sc[1] = select(0.0, sc[0] / s1, nz);
    } else if (P.mode == 1u) {
        sc[3] = s1;
        let nz = sc[0] != 0.0;
        sc[2] = select(0.0, s2 / sc[0], nz);
        sc[0] = s2;
    } else {
        sc[3] = s1;
        sc[0] = s2;
        sc[2] = 0.0;
    }
}
