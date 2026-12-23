// list_gather.wgsl — WGSL sibling of shaders/glsl/list_gather.comp.
// Pulls listed elements out of a per-vertex buffer into a packed one, so the CPU reads
// back what a stroke touched instead of the whole buffer: packed[base + i*stride + k] =
// full[ids[i]*stride + k]. Values are moved as raw bits, so any 32-bit type works.
// See CONVENTIONS.md. Bindings mirror ComputeBinding:
//   56 ids (read)  57 packed (read_write)  58 full (read)  63 Params

struct Params {
    count  : u32,   // 0   ids in the list
    stride : u32,   // 4   32-bit words per element (1 mask / colour / density, 3 positions)
    base   : u32,   // 8   first word written in `packed`
    _pad   : u32,   // 12  (struct = 16)
};

@group(0) @binding(56) var<storage, read>       ids         : array<u32>;
@group(0) @binding(57) var<storage, read_write> packed_data : array<u32>;
@group(0) @binding(58) var<storage, read>       full_data   : array<u32>;
@group(0) @binding(63) var<uniform>             P           : Params;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3<u32>,
        @builtin(num_workgroups)        nwg : vec3<u32>) {
    let i = gid.x + gid.y * nwg.x * 256u;   // linear id: gpu::dispatch_1d may fold the count into rows
    if (i >= P.count) {
        return;
    }
    let v = ids[i];
    for (var k = 0u; k < P.stride; k = k + 1u) {
        packed_data[P.base + i * P.stride + k] = full_data[v * P.stride + k];
    }
}
