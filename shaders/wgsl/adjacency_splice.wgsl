// adjacency_splice.wgsl — WGSL sibling of shaders/glsl/adjacency_splice.comp.
// After a local topology edit: makes the new packed vertex -> triangle table out of the
// old one plus the lists that changed, so only those cross the bus. Every other list is
// copied and slid along by however much the changed ones before it grew or shrank. The
// result is word for word the table Mesh::build_adjacency makes (Mesh::splice_adjacency
// is the CPU's twin of this), so the kernels that read it know nothing of the edit.
//
// edit[] = 5 words per changed vertex, ascending by id, then their new lists:
//   [id, new start, new end, slide of what follows (two's complement), list's first word]
// One thread per new vertex, plus one for the closing offset.
// See CONVENTIONS.md. Bindings mirror ComputeBinding:
//   4 old offsets (read)  5 old list (read)  57 edit (read)
//   59 new offsets (read_write)  60 new list (read_write)  63 Params

struct Params {
    changed      : u32,   // 0   changed vertices in edit[]
    vertex_count : u32,   // 4   vertices after the edit
    list_count   : u32,   // 8   list entries after the edit (the closing offset)
    _pad         : u32,   // 12  (struct = 16)
};

@group(0) @binding(4)  var<storage, read>       old_offset : array<u32>;
@group(0) @binding(5)  var<storage, read>       old_list   : array<u32>;
@group(0) @binding(57) var<storage, read>       edit       : array<u32>;
@group(0) @binding(59) var<storage, read_write> new_offset : array<u32>;
@group(0) @binding(60) var<storage, read_write> new_list   : array<u32>;
@group(0) @binding(63) var<uniform>             P          : Params;

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3<u32>,
        @builtin(num_workgroups)        nwg : vec3<u32>) {
    let v = gid.x + gid.y * nwg.x * 256u;   // linear id: gpu::dispatch_1d may fold the count into rows
    if (v > P.vertex_count) {
        return;
    }
    if (v == P.vertex_count) {
        new_offset[v] = P.list_count;
        return;
    }
    // Changed vertices with an id <= v.
    var lo = 0u;
    var hi = P.changed;
    while (lo < hi) {
        let mid = (lo + hi) / 2u;
        let id = edit[mid * 5u];
        if (id <= v) {
            lo = mid + 1u;
        } else {
            hi = mid;
        }
    }
    var slide = 0u;
    if (lo > 0u) {
        let e = (lo - 1u) * 5u;
        if (edit[e] == v) {
            let first = edit[e + 1u];
            let n = edit[e + 2u] - first;
            let from_word = edit[e + 4u];
            new_offset[v] = first;
            for (var j = 0u; j < n; j = j + 1u) {
                new_list[first + j] = edit[from_word + j];
            }
            return;
        }
        slide = edit[e + 3u];
    }
    let a = old_offset[v];
    let b = old_offset[v + 1u];
    new_offset[v] = a + slide;              // u32 wraps, so a negative slide works too
    for (var j = a; j < b; j = j + 1u) {
        new_list[j + slide] = old_list[j];
    }
}
