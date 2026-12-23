// limb_drag.wgsl
// Pass 1 of the limb brush, once per dab: INCREMENTAL grab — positions[v] += this dab's
// world delta plus the tip's turn, times the captured weight, damped by (1 - mask).
//  - Only what is still near the moving tip keeps coming (near_tip). The shaft behind it
//    stays where the hand laid it, which is what makes a limb follow a curved pull.
//  - The tip turns to face the pull. A cap that only slides leaves a flat ribbon wherever
//    the pull runs across it.
// Incremental (vs move's absolute init+total) so the relax accumulates. Reuses the move
// capture's affected/weights buffers. See CONVENTIONS.md.
//
// Bindings mirror the ComputeBinding enum in include/compute.h:
//   0 positions (read_write)   8 affected (read)   9 weights (read)
//   12 mask (read)             63 params UBO (BIND_PARAMS)

struct Params {
    delta    : vec3<f32>,   // 0   this dab's world-space drag increment
    radius   : f32,         // 12  world brush radius
    tip      : vec3<f32>,   // 16  where the grabbed point is before this dab
    turn_cos : f32,         // 28
    turn     : vec3<f32>,   // 32  turn axis * sin(angle), zero = straight on
    _pad0    : f32,         // 44
};

struct Affected {
    count : u32,
    ids   : array<u32>,
};

@group(0) @binding(0)  var<storage, read_write> positions    : array<f32>;
@group(0) @binding(8)  var<storage, read>       affected     : Affected;
@group(0) @binding(9)  var<storage, read>       move_weights : array<vec2<f32>>;
@group(0) @binding(12) var<storage, read>       mask         : array<f32>;
@group(0) @binding(63) var<uniform>             P            : Params;

// This dab's displacement of a point at full weight, in the painted lobe's own space.
fn limb_step(p : vec3<f32>) -> vec3<f32> {
    let q = p - P.tip;
    let near_tip = 1.0 - smoothstep(0.7, 2.5, length(q) / P.radius);
    // Rodrigues minus the identity: axis*sin is given, (1-cos)/sin^2 = 1/(1+cos).
    let c = cross(P.turn, q);
    let turned = c + cross(P.turn, c) / (1.0 + P.turn_cos);
    return (P.delta + turned) * near_tip;
}

@compute @workgroup_size(256)
fn main(@builtin(global_invocation_id) gid : vec3<u32>,
        @builtin(num_workgroups)        nwg : vec3<u32>) {
    let idx = gid.x + gid.y * nwg.x * 256u;   // linear id: gpu::dispatch_1d may fold the count into rows
    if (idx >= affected.count) {
        return;
    }
    let v = affected.ids[idx];

    let w = move_weights[v];
    let p = vec3<f32>(positions[v*3u], positions[v*3u + 1u], positions[v*3u + 2u]);
    // Mirror lobe (w.y): the same step in the flipped space, flipped back; w.y is 0 when
    // mirror is off, so the term vanishes.
    let flip = vec3<f32>(-1.0, 1.0, 1.0);
    let a = limb_step(p);
    let b = limb_step(p * flip) * flip;
    let mscale = 1.0 - mask[v];
    let d = (a * w.x + b * w.y) * mscale;

    positions[v*3u + 0u] = positions[v*3u + 0u] + d.x;
    positions[v*3u + 1u] = positions[v*3u + 1u] + d.y;
    positions[v*3u + 2u] = positions[v*3u + 2u] + d.z;
}
