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
// Three modes, so the cost follows the folds and not the stroke. 0 marks the stroke's
// verts. 1 looks for folds among them, one fan each, and lists every folded vertex with its
// ring. 2 relaxes that list, sized on the GPU (dirty_args reads fold_list[0]); a fold that
// spreads brings its ring onto the list for the next pass, but never a vertex the stroke
// didn't touch, whose move its undo entry would miss. Relaxing used to run over the whole
// stroke in all 16 passes, seven fans per healthy vertex (2 s for 338k verts on a Vega 8).
// A pass whose predecessor met no fold does nothing. Folds outside the stroke don't count.
//
// fold_list: [0] how many ids, [1 + pass] folded verts that pass met, [ids_at..] the ids.
//
// Bindings mirror the ComputeBinding enum in include/compute.h:
//   0 positions (read_write)   2 indices (read)   4 adj_offset (read)
//   5 adj_list (read)          6 dirty verts (read)   12 mask (read)
//   49 stroke / list marks (atomic)   54 fold list (atomic)   63 params UBO (BIND_PARAMS)

struct Params {
    dirty_count  : u32,   // 0
    strength     : f32,   // 4   fraction of the way to the one-ring centre per pass
    threshold    : f32,   // 8   coherence below this = folded (0.5, as [frames] CHECK)
    pass_index   : u32,   // 12  counter slot this pass adds to
    mode         : u32,   // 16  0 mark, 1 find, 2 relax
    stamp        : u32,   // 20  mark value: in the stroke; + 1: listed too
    vertex_count : u32,   // 24
    ids_at       : u32,   // 28  where the ids start in fold_list
};

@group(0) @binding(0)  var<storage, read_write> positions   : array<f32>;
@group(0) @binding(2)  var<storage, read>       indices     : array<u32>;
@group(0) @binding(4)  var<storage, read>       adj_offset  : array<u32>;
@group(0) @binding(5)  var<storage, read>       adj_list    : array<u32>;
@group(0) @binding(6)  var<storage, read>       dirty_verts : array<u32>;
@group(0) @binding(12) var<storage, read>       mask        : array<f32>;
@group(0) @binding(49) var<storage, read_write> mark        : array<atomic<u32>>;
@group(0) @binding(54) var<storage, read_write> fold_list   : array<atomic<u32>>;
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

// Put a stroke vertex on the list, once. (compareExchangeWeak may fail for no reason, so
// it is asked again until the mark itself says no.)
fn claim(w : u32) {
    loop {
        let r = atomicCompareExchangeWeak(&mark[w], P.stamp, P.stamp + 1u);
        if (r.exchanged) {
            let slot = atomicAdd(&fold_list[0], 1u);
            atomicStore(&fold_list[P.ids_at + slot], w);
            return;
        }
        if (r.old_value != P.stamp) {
            return;
        }
    }
}

fn claim_fan(v : u32) {
    claim(v);
    let e = adj_offset[v + 1u];
    for (var j = adj_offset[v]; j < e; j = j + 1u) {
        let t = adj_list[j];
        claim(indices[t * 3u]);
        claim(indices[t * 3u + 1u]);
        claim(indices[t * 3u + 2u]);
    }
}

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3<u32>,
        @builtin(num_workgroups)        nwg : vec3<u32>) {
    let di = gid.x + gid.y * nwg.x * 256u;   // linear id: gpu::dispatch_1d may fold the count into rows
    if (P.mode < 2u) {
        if (di >= P.dirty_count) {
            return;
        }
        let d = dirty_verts[di];
        if (d >= P.vertex_count) {
            return;
        }
        if (P.mode == 0u) {
            atomicStore(&mark[d], P.stamp);
            return;
        }
        if (mask[d] >= 1.0) {
            return;
        }
        if (coherence(d) >= P.threshold) {
            return;
        }
        atomicAdd(&fold_list[1], 1u);
        claim_fan(d);
        return;
    }

    let before = atomicLoad(&fold_list[P.pass_index]);   // the pass before met none: done
    if (before == 0u) {
        return;
    }
    let listed = atomicLoad(&fold_list[0]);
    if (di >= min(listed, P.vertex_count)) {
        return;
    }
    // A slot claimed while this pass runs may not be written yet and hold an old stroke's
    // id: only what is on this stroke's list may move.
    let v = atomicLoad(&fold_list[P.ids_at + di]);
    if (v >= P.vertex_count) {
        return;
    }
    let on_list = atomicLoad(&mark[v]);
    if (on_list != P.stamp + 1u) {
        return;
    }

    let mscale = 1.0 - mask[v];
    if (mscale <= 0.0) {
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
        if (!self_folded) {
            // each ring vertex shows up in two fans; checking only 'a' still covers all
            if (coherence(a) < P.threshold) {
                near_fold = true;
                claim(a);
            }
        }
    }
    if (!self_folded && !near_fold) {
        return;
    }
    if (self_folded) {
        atomicAdd(&fold_list[1u + P.pass_index], 1u);
        claim_fan(v);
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
