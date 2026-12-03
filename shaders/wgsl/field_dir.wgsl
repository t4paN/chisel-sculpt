// field_dir.wgsl
// Lockstep with shaders/glsl/field_dir.comp.
//
// Patch layout cross field (layout_gpu.cpp), the conjugate-gradient direction: p = z + be p, be from field_sum.
//
// Bindings: 55 z · 56 p · 59 scalars · 63 Params

struct Params { nf : u32, ng : u32, mode : u32, pad0 : u32 };

@group(0) @binding(55) var<storage, read>       z  : array<vec2<f32>>;
@group(0) @binding(56) var<storage, read_write> p  : array<vec2<f32>>;
@group(0) @binding(59) var<storage, read>       sc : array<f32>;     // rz, al, be, rr, pAp
@group(0) @binding(63) var<uniform>             P  : Params;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3<u32>, @builtin(num_workgroups) nwg : vec3<u32>) {
    let f = gid.x + gid.y * nwg.x * 256u;
    if (f >= P.nf) { return; }
    p[f] = z[f] + sc[2] * p[f];
}
