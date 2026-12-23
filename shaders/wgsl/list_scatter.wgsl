// list_scatter.wgsl — WGSL sibling of shaders/glsl/list_scatter.comp.
// The way back from list_gather: writes packed elements to their places in a
// per-vertex (or per-triangle) buffer, full[ids[i]*stride + k] = packed[i*stride + k].
// One upload and one dispatch however scattered the ids are. The ids must be distinct.
// See CONVENTIONS.md. Bindings mirror ComputeBinding:
//   56 ids (read)  57 packed (read)  58 full (read_write)  63 Params

struct Params {
    count  : u32,   // 0   ids in the list
    stride : u32,   // 4   32-bit words per element
    base   : u32,   // 8   first word read from `packed`
    _pad   : u32,   // 12  (struct = 16)
};

@group(0) @binding(56) var<storage, read>       ids         : array<u32>;
@group(0) @binding(57) var<storage, read>       packed_data : array<u32>;
@group(0) @binding(58) var<storage, read_write> full_data   : array<u32>;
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
        full_data[v * P.stride + k] = packed_data[P.base + i * P.stride + k];
    }
}
