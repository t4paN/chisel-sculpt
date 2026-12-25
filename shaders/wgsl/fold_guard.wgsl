// fold_guard.wgsl
// Pen-up fold guard. Lockstep with shaders/glsl/fold_guard.comp.
//
// A vertex whose fan has folded over itself (two walls of a crease pushed through each
// other, typically by inflate or by crease dabs piling up) has a normal that is noise,
// and the detail the multires layers store against it comes back in an arbitrary
// direction the next time the levels are rebuilt: spikes, often much later. This pass
// runs over the stroke's touched verts before the pen-up diff writes them into the
// levels, so what gets stored is already unfolded, and the fix is part of the stroke's
// own undo entry.
//
// The test is the [frames] CHECK one (multires_stack.cpp): coherence = |sum of the unit
// face normals| / faces, folded below the threshold (0.5). Only a folded vertex moves,
// toward the centre of its one-ring (umbrella), and its ring follows at half strength, so a
// sharp but healthy crease away from any fold keeps its edge. Mask-shielded like autosmooth. In place, like stroke_smooth_apply: neighbours
// read mid-pass may be old or new, which a relax step tolerates; the caller runs a few
// passes. Each pass counts the folded verts it met into fold_count[pass_index].
//
// Pass 0 only counts, and a pass whose predecessor met no fold does nothing. Almost every
// stroke is clean, and finding that out in a relax pass is dear: a healthy vertex tests
// its whole ring too, seven fans instead of one, and used to do so in all 16 passes
// (2 s for 338k verts on a Vega 8). Folds outside the stroke's own verts don't count.
//
// Bindings mirror the ComputeBinding enum in include/compute.h:
//   0 positions (read_write)   2 indices (read)   4 adj_offset (read)
//   5 adj_list (read)          6 dirty verts (read)   12 mask (read)
//   54 fold counters (atomic)  63 params UBO (BIND_PARAMS)

struct Params {
    dirty_count : u32,   // 0
    strength    : f32,   // 4   fraction of the way to the one-ring centre per pass
    threshold   : f32,   // 8   coherence below this = folded (0.5, as [frames] CHECK)
    pass_index  : u32,   // 12  counter slot this pass adds to
};

@group(0) @binding(0)  var<storage, read_write> positions   : array<f32>;
@group(0) @binding(2)  var<storage, read>       indices     : array<u32>;
@group(0) @binding(4)  var<storage, read>       adj_offset  : array<u32>;
@group(0) @binding(5)  var<storage, read>       adj_list    : array<u32>;
@group(0) @binding(6)  var<storage, read>       dirty_verts : array<u32>;
@group(0) @binding(12) var<storage, read>       mask        : array<f32>;
@group(0) @binding(54) var<storage, read_write> fold_count  : array<atomic<u32>>;
@group(0) @binding(63) var<uniform>             P           : Params;

fn vpos(i : u32) -> vec3<f32> {
    return vec3<f32>(positions[i * 3u], positions[i * 3u + 1u], positions[i * 3u + 2u]);
}

// Fan coherence of vertex u: |sum of unit face normals| / faces (2.0 = no usable face).
fn coherence(u : u32) -> f32 {
    var nsum = vec3<f32>(0.0, 0.0, 0.0);
    var faces = 0u;
    let s = adj_offset[u];
    let e = adj_offset[u + 1u];
    for (var j = s; j < e; j = j + 1u) {
        let t = adj_list[j];
        let p0 = vpos(indices[t * 3u]);
        let fn_ = cross(vpos(indices[t * 3u + 1u]) - p0, vpos(indices[t * 3u + 2u]) - p0);
        let L = length(fn_);
        if (L >= 1e-20) {               // a degenerate triangle carries no direction
            nsum = nsum + fn_ / L;
            faces = faces + 1u;
        }
    }
    if (faces == 0u) {
        return 2.0;
    }
    return length(nsum) / f32(faces);
}

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3<u32>,
        @builtin(num_workgroups)        nwg : vec3<u32>) {
    let di = gid.x + gid.y * nwg.x * 256u;   // linear id: gpu::dispatch_1d may fold the count into rows
    if (di >= P.dirty_count) {
        return;
    }
    if (P.pass_index > 0u) {
        let before = atomicLoad(&fold_count[P.pass_index - 1u]);
        if (before == 0u) {
            return;
        }
    }
    let v = dirty_verts[di];

    let mscale = 1.0 - mask[v];
    if (mscale <= 0.0) {
        return;
    }

    if (P.pass_index == 0u) {
        let coh = coherence(v);
        if (coh < P.threshold) {
            atomicAdd(&fold_count[0], 1u);
        }
        return;
    }

    // A folded vertex moves at full strength. Its ring moves too, at half: when the
    // neighbours are tangled as well, the centre of the ring sits inside the fold and
    // moving the vertex alone stalls, so the knot is loosened from the outside in.
    let self_folded = coherence(v) < P.threshold;
    var near_fold = false;
    var ring = vec3<f32>(0.0, 0.0, 0.0);   // the fan's other corners, for the umbrella centre
    var rcount = 0.0;
    let start = adj_offset[v];
    let end = adj_offset[v + 1u];
    for (var j = start; j < end; j = j + 1u) {
        let t = adj_list[j];
        let i0 = indices[t * 3u];
        let i1 = indices[t * 3u + 1u];
        let i2 = indices[t * 3u + 2u];
        var a = i1;
        var b = i2;
        if (v == i1) {
            a = i0;
        } else if (v == i2) {
            a = i0;
            b = i1;
        }
        ring = ring + vpos(a) + vpos(b);
        rcount = rcount + 2.0;
        if (!self_folded && !near_fold) {
            // each ring vertex shows up in two fans; checking only 'a' still covers all
            if (coherence(a) < P.threshold) {
                near_fold = true;
            }
        }
    }
    if (!self_folded && !near_fold) {
        return;
    }
    if (self_folded) {
        atomicAdd(&fold_count[P.pass_index], 1u);
    }
    if (rcount <= 0.0) {
        return;
    }
    var w = 0.5;
    if (self_folded) {
        w = 1.0;
    }
    let p = vpos(v);
    let c = ring / rcount;
    let np = p + (c - p) * (P.strength * w * mscale);
    positions[v * 3u]      = np.x;
    positions[v * 3u + 1u] = np.y;
    positions[v * 3u + 2u] = np.z;
}
