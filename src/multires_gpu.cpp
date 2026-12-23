#include "multires_gpu.h"
#include "multires_stack.h"
#include "compute.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

// Coalesce an unsorted vert-ID list into contiguous runs, bridging gaps <= GAP.
// Same rationale as brush.cpp's banded readback: mirror twins and remesh scatter
// touched verts across wide index spans, so one glBufferSubData per run beats both
// a per-vert call storm and a single span that drags the gaps across the bus.
namespace {
struct Run { uint32_t first, count; };
constexpr uint32_t RUN_GAP = 256;

void coalesce(const std::vector<uint32_t>& verts, std::vector<Run>& out) {
    out.clear();
    if (verts.empty()) return;
    static std::vector<uint32_t> sorted;
    sorted.assign(verts.begin(), verts.end());
    std::sort(sorted.begin(), sorted.end());
    uint32_t first = sorted[0], last = sorted[0];
    for (size_t i = 1; i < sorted.size(); i++) {
        uint32_t v = sorted[i];
        if (v == last) continue;
        if (v - last > RUN_GAP) { out.push_back({first, last - first + 1}); first = v; }
        last = v;
    }
    out.push_back({first, last - first + 1});
}

// Interleave a contiguous run of SOA base positions into an AOS float3 scratch.
void interleave_base(const MultiresStack& stack, uint32_t first, uint32_t count,
                     std::vector<float>& scratch) {
    scratch.resize((size_t)count * 3);
    for (uint32_t i = 0; i < count; i++) {
        uint32_t v = first + i;
        scratch[i*3+0] = stack.base.pos_x[v];
        scratch[i*3+1] = stack.base.pos_y[v];
        scratch[i*3+2] = stack.base.pos_z[v];
    }
}
} // namespace

void MultiresGPU::ensure(uint32_t vertex_count, uint32_t base_vertex_count) {
    if (!supported || !dev) return;

    // Grow-only seam buffers (release + create on grow; WebGPU has no in-place
    // resize). Usage::Storage — these are read/written by the diff/apply kernels.
    // Also shrinks past twice the need: a trip down from L8 otherwise kept 1.4 GB of
    // L8-sized layers. Only upload_level calls this, and it refills both right after.
    if (capacity < vertex_count || (uint64_t)capacity > (uint64_t)vertex_count * 2u
        || !disp_ssbo.handle || !frames_ssbo.handle) {
        gpu::release_buffer(disp_ssbo);
        gpu::release_buffer(frames_ssbo);
        disp_ssbo   = gpu::create_buffer(*dev, nullptr,
                          (uint64_t)vertex_count * 3 * sizeof(float), gpu::Usage::Storage);
        frames_ssbo = gpu::create_buffer(*dev, nullptr,
                          (uint64_t)vertex_count * 9 * sizeof(float), gpu::Usage::Storage);
        capacity = vertex_count;
    }

    if (base_capacity < base_vertex_count || !base_ssbo.handle) {
        gpu::release_buffer(base_ssbo);
        base_ssbo = gpu::create_buffer(*dev, nullptr,
                        (uint64_t)base_vertex_count * 3 * sizeof(float), gpu::Usage::Storage);
        base_capacity = base_vertex_count;
    }
}

void MultiresGPU::grow_base(uint32_t base_vertex_count, uint32_t keep) {
    if (!supported || !dev || base_capacity >= base_vertex_count) return;
    base_capacity = gpu::grown_rows(base_vertex_count, base_capacity, 3 * sizeof(float));
    gpu::grow_buffer(*dev, base_ssbo, (uint64_t)base_capacity * 3 * sizeof(float),
                     (uint64_t)keep * 3 * sizeof(float), gpu::Usage::Storage);
}

void MultiresGPU::upload_level(const MultiresStack& stack, int abs_level,
                               const gpu::Buffer* disp_src, const gpu::Buffer* frames_src) {
    if (!supported || !dev || !stack.locked) return;

    uint32_t base_vc = stack.base.vertex_count();

    if (abs_level == stack.base_level) {
        ensure(1, base_vc);   // disp/frames unused at base; keep them non-null
        static std::vector<float> scratch;
        interleave_base(stack, 0, base_vc, scratch);
        gpu::write_buffer(*dev, base_ssbo, 0, scratch.data(),
                          (uint64_t)base_vc * 3 * sizeof(float));
        level = abs_level;
        return;
    }

    int k = abs_level - stack.base_level - 1;
    if (k < 0 || k >= (int)stack.disp.size()) return;

    uint32_t vc = (uint32_t)stack.disp[k].size();
    ensure(vc, base_vc);

    const uint64_t disp_bytes = (uint64_t)vc * 3 * sizeof(float);
    if (disp_src && disp_src->handle && disp_src->size >= disp_bytes)
        gpu::copy_buffer(*dev, *disp_src, 0, disp_ssbo, 0, disp_bytes);
    else
        gpu::write_buffer(*dev, disp_ssbo, 0, stack.disp[k].data(), disp_bytes);

    // frames[k] is lazily populated by cascade; upload only when present.
    if (k < (int)stack.frames.size() && stack.frames[k].size() == vc) {
        const uint64_t frame_bytes = (uint64_t)vc * 9 * sizeof(float);
        if (frames_src && frames_src->handle && frames_src->size >= frame_bytes)
            gpu::copy_buffer(*dev, *frames_src, 0, frames_ssbo, 0, frame_bytes);
        else
            gpu::write_buffer(*dev, frames_ssbo, 0, stack.frames[k].data(), frame_bytes);
    }
    level = abs_level;

#ifdef CHISEL_DEBUG_MULTIRES
    // Validate the disp mirror against CPU truth (Phase 1 has no consumer yet, so
    // this readback is the only thing proving the SSBO copy is correct).
    {
        static std::vector<float> chk;
        chk.resize((size_t)vc * 3);
        gpu::read_buffer(*dev, disp_ssbo, 0, (uint64_t)vc * 3 * sizeof(float), chk.data());
        double maxe = 0.0;
        for (uint32_t v = 0; v < vc; v++) {
            maxe = std::max(maxe, (double)std::fabs(chk[v*3+0] - stack.disp[k][v].x));
            maxe = std::max(maxe, (double)std::fabs(chk[v*3+1] - stack.disp[k][v].y));
            maxe = std::max(maxe, (double)std::fabs(chk[v*3+2] - stack.disp[k][v].z));
        }
        std::printf("[mgpu][debug] upload_level L%d disp mirror max|err|=%.3e (%u verts)\n",
                    abs_level, maxe, vc);
    }
#endif
}

void MultiresGPU::upload_disp_partial(const MultiresStack& stack, int abs_level,
                                      const std::vector<uint32_t>& verts) {
    if (!supported || !dev || abs_level != level || verts.empty()) return;

    static std::vector<Run> runs;
    coalesce(verts, runs);

    if (abs_level == stack.base_level) {
        static std::vector<float> scratch;
        for (const Run& r : runs) {
            if (r.first + r.count > stack.base.vertex_count()) continue;
            interleave_base(stack, r.first, r.count, scratch);
            gpu::write_buffer(*dev, base_ssbo, (uint64_t)r.first * 3 * sizeof(float),
                              scratch.data(), (uint64_t)r.count * 3 * sizeof(float));
        }
        return;
    }

    int k = abs_level - stack.base_level - 1;
    if (k < 0 || k >= (int)stack.disp.size()) return;
    const std::vector<Vec3>& disp = stack.disp[k];

    for (const Run& r : runs) {
        if (r.first + r.count > disp.size()) continue;
        gpu::write_buffer(*dev, disp_ssbo, (uint64_t)r.first * 3 * sizeof(float),
                          &disp[r.first], (uint64_t)r.count * 3 * sizeof(float));
    }
}

void MultiresGPU::snapshot_positions(const gpu::Buffer& pos_vbo, uint32_t vertex_count) {
    if (!supported || !dev || vertex_count == 0) return;

    // Lazy grow-only resize (seam-owned), then a GPU→GPU copy of the active entity's
    // working VBO range through the seam copy primitive. Mirrors
    // ComputeState::snapshot_stroke_normals.
    if (snap_pos_capacity < vertex_count || !snap_pos_ssbo.handle) {
        gpu::release_buffer(snap_pos_ssbo);
        snap_pos_capacity = gpu::grown_rows(vertex_count, snap_pos_capacity, 3 * sizeof(float));
        snap_pos_ssbo = gpu::create_buffer(*dev, nullptr,
                            (uint64_t)snap_pos_capacity * 3 * sizeof(float), gpu::Usage::Storage);
    }

    gpu::copy_buffer(*dev, pos_vbo, 0, snap_pos_ssbo, 0,
                     (uint64_t)vertex_count * 3 * sizeof(float));
}

void MultiresGPU::mark_cpu_dirty(const std::vector<uint32_t>& verts) {
    if (!supported || verts.empty()) return;
    cpu_dirty = true;
    for (uint32_t v : verts) {
        if (v >= dirty_flag.size()) dirty_flag.resize((size_t)v + 1, 0);
        if (dirty_flag[v]) continue;
        dirty_flag[v] = 1;
        dirty_verts.push_back(v);
    }
}

void MultiresGPU::ensure_stale(uint32_t vertex_count) {
    if (!supported || !dev || vertex_count == 0) return;
    if (stale_capacity >= vertex_count && stale_mark_ssbo.handle) {
        // Ids are indices into ONE numbering. Nothing may be pending across a level
        // switch (materialize runs first), so a new vertex count only needs the list
        // restarted — but say so if that invariant was broken.
        if (stale_vc != vertex_count) {
            if (stale_pending)
                std::printf("[mgpu] TRIPWIRE: stale list held ids for %u verts, now %u — "
                            "dropped unmaterialized\n", stale_vc, vertex_count);
            const uint32_t header[2] = { 0, 0 };
            gpu::write_buffer(*dev, stale_list_ssbo, 0, header, sizeof(header));
            if (++stale_stamp == 0) { gpu::clear_buffer(*dev, stale_mark_ssbo, 0); stale_stamp = 1; }
            stale_pending = false;
            stale_vc = vertex_count;
        }
        return;
    }
    if (stale_pending)
        std::printf("[mgpu] TRIPWIRE: stale list regrown with ids pending — dropped\n");
    gpu::release_buffer(stale_mark_ssbo);
    gpu::release_buffer(stale_list_ssbo);
    stale_capacity = gpu::grown_rows(vertex_count, stale_capacity, sizeof(uint32_t));
    stale_mark_ssbo = gpu::create_buffer(*dev, nullptr, (uint64_t)stale_capacity * sizeof(uint32_t),
                                         gpu::Usage::Storage);
    stale_list_ssbo = gpu::create_buffer(*dev, nullptr, ((uint64_t)stale_capacity + 2) * sizeof(uint32_t),
                                         gpu::Usage::Storage);
    gpu::clear_buffer(*dev, stale_mark_ssbo, 0);
    gpu::clear_buffer(*dev, stale_list_ssbo, 0);
    stale_stamp = 1;
    stale_vc = vertex_count;
    stale_pending = false;
}

// Pull the GPU-side stale list into dirty_verts, then empty it. Blocking, but it only
// runs inside materialize_cpu, which is already a waiting point (level switch, save,
// remesh, object switch). The ids come down in 1M-id chunks to bound the scratch —
// the web heap is 32-bit.
static void pull_stale_list(MultiresGPU& m, uint32_t vertex_count) {
    if (!m.stale_pending || !m.stale_list_ssbo.handle) return;
    m.stale_pending = false;
    // The header with the first ids behind it: a stroke's list fits, and every blocking
    // read is a full round trip to the GPU, whatever its size.
    static std::vector<uint32_t> head;
    head.resize(std::min<size_t>((size_t)m.stale_capacity + 2, 2u + (1u << 16)));
    gpu::read_buffer(*m.dev, m.stale_list_ssbo, 0, (uint64_t)head.size() * sizeof(uint32_t), head.data());
    uint32_t n = head[1];
    if (n > m.stale_capacity) n = m.stale_capacity;
    if (m.stale_vc != vertex_count) {
        std::printf("[mgpu] TRIPWIRE: stale list holds %u ids for %u verts, mesh has %u — "
                    "not applied\n", n, m.stale_vc, vertex_count);
        n = 0;
    }
    static std::vector<uint32_t> ids;
    const uint32_t have = std::min(n, (uint32_t)head.size() - 2);
    ids.assign(head.begin() + 2, head.begin() + 2 + have);
    m.mark_cpu_dirty(ids);
    constexpr uint32_t kChunk = 1u << 20;
    for (uint32_t off = have; off < n; off += kChunk) {
        const uint32_t c = std::min(kChunk, n - off);
        ids.resize(c);
        gpu::read_buffer(*m.dev, m.stale_list_ssbo, (uint64_t)(2 + off) * sizeof(uint32_t),
                         (uint64_t)c * sizeof(uint32_t), ids.data());
        m.mark_cpu_dirty(ids);
    }
    const uint32_t zero[2] = { 0, 0 };
    gpu::write_buffer(*m.dev, m.stale_list_ssbo, 0, zero, sizeof(zero));
    if (++m.stale_stamp == 0) { gpu::clear_buffer(*m.dev, m.stale_mark_ssbo, 0); m.stale_stamp = 1; }
}

// Forget the dirty set. O(dirty), not O(vertex count): only the flags that were set
// get cleared.
static void clear_dirty(std::vector<uint32_t>& verts, std::vector<uint8_t>& flag) {
    for (uint32_t v : verts)
        if (v < flag.size()) flag[v] = 0;
    verts.clear();
}

void MultiresGPU::materialize_cpu(MultiresStack& stack, Mesh& mesh, const gpu::Buffer& vbo_pos,
                                  std::vector<uint32_t>* pulled) {
    if (!supported || !cpu_dirty) return;
    const auto t0 = std::chrono::steady_clock::now();
    pull_stale_list(*this, mesh.vertex_count());
    const size_t n_dirty = dirty_verts.size();

    // Inverse of upload_disp_partial: read the mirrored level's GPU storage back
    // into CPU disp/base for the dirty verts, in coalesced runs. After this the CPU
    // copy matches the GPU again, so cascade/projection/save can read CPU truth.
    static std::vector<Run> runs;
    coalesce(dirty_verts, runs);

    // Then merge the runs into chunks of up to kChunkVerts, bridging any gap. Each run
    // is one blocking read, and a blocking read is a full GPU round trip — in the
    // browser a suspended frame. Hundreds of small runs made one flush cost seconds
    // (146K verts in 385 runs: 6.4 s on the web, 5.6M in 2860 runs: 1.5 s on GL).
    // Bridging is safe for the same reason RUN_GAP is: at the active level the GPU
    // copy is the truth for every vertex, so the unchanged ones read back equal.
    // The chunk cap bounds the de-interleave scratch (12 MB) — the web heap is 32-bit.
    constexpr uint32_t kChunkVerts = 1u << 20;
    if (runs.size() > 1) {
        size_t w = 0;
        for (size_t i = 1; i < runs.size(); i++) {
            const uint32_t end = runs[i].first + runs[i].count;
            if (end - runs[w].first <= kChunkVerts) runs[w].count = end - runs[w].first;
            else runs[++w] = runs[i];
        }
        runs.resize(w + 1);
    }

    // Scattered ids can still drag most of the mesh along (a dyntopo stroke's new verts
    // sit at the end of the buffers, its old ones anywhere): when the chunks are mostly
    // bystanders, have the GPU pack the stale verts instead. Position and storage layer
    // come down together, one round trip for both.
    const bool at_base = level == stack.base_level;
    const int  layer_k = level - stack.base_level - 1;
    const bool has_layer = at_base || (layer_k >= 0 && layer_k < (int)stack.disp.size());
    const uint32_t vcount = mesh.vertex_count();
    uint64_t span = 0;
    for (const Run& r : runs) span += r.count;
    static std::vector<uint32_t> packed;
    bool gathered = false;
    if (lists && lists->has_lists() && vbo_pos.handle && has_layer && !dirty_verts.empty()
        && ComputeState::list_is_sparse(n_dirty, span)
        && *std::max_element(dirty_verts.begin(), dirty_verts.end())
               < (at_base ? std::min(vcount, stack.base.vertex_count())
                          : (uint32_t)std::min<size_t>(vcount, stack.disp[layer_k].size()))) {
        packed.resize(n_dirty * 6);
        const ComputeState::GatherSource srcs[2] = { { &vbo_pos, 3 }, { at_base ? &base_ssbo : &disp_ssbo, 3 } };
        gathered = lists->gather_read(srcs, 2, dirty_verts.data(), (uint32_t)n_dirty, packed.data());
    }
    // Packed values are raw words: element i of source s, component c.
    auto word = [&](int s, size_t i, int c) {
        float f;
        std::memcpy(&f, &packed[(s * n_dirty + i) * 3 + c], sizeof f);
        return f;
    };

    // Surface sync (2c-i): pull the working VBO positions back into mesh.pos for the
    // same runs — the GPU brush wrote the VBO in place and the pen-up readback no
    // longer copies it down (2c-iv), so the live surface readers need it here.
    // mesh.pos is SOA, the VBO is interleaved float3, so de-interleave per run.
    if (vbo_pos.handle) {
        if (gathered) {
            for (size_t i = 0; i < n_dirty; i++) {
                const uint32_t v = dirty_verts[i];
                mesh.pos_x[v] = word(0, i, 0); mesh.pos_y[v] = word(0, i, 1); mesh.pos_z[v] = word(0, i, 2);
            }
        } else {
            static std::vector<float> pos_scratch;
            for (const Run& r : runs) {
                if (r.first + r.count > vcount) continue;
                pos_scratch.resize((size_t)r.count * 3);
                gpu::read_buffer(*dev, vbo_pos, (uint64_t)r.first * 3 * sizeof(float),
                                 (uint64_t)r.count * 3 * sizeof(float), pos_scratch.data());
                for (uint32_t i = 0; i < r.count; i++) {
                    uint32_t v = r.first + i;
                    mesh.pos_x[v] = pos_scratch[i*3+0];
                    mesh.pos_y[v] = pos_scratch[i*3+1];
                    mesh.pos_z[v] = pos_scratch[i*3+2];
                }
            }
        }

        // Normals must track the positions we just pulled. The flip leaves
        // mesh.norm_* covering only the moved (snap_list) verts and skips the
        // 1-ring, so a later upload_mesh / upload_display (both read mesh.norm_*
        // directly, renderer.cpp) would shade the surface with stale normals.
        // Recompute the affected (1-ring) normals from the fresh CPU positions so
        // this choke hands back a fully self-consistent mesh. Partial + no heap
        // churn, matching the no-full-iterate rule.
        mesh.recompute_normals_partial(dirty_verts);
    }

    if (gathered && at_base) {
        for (size_t i = 0; i < n_dirty; i++) {
            const uint32_t v = dirty_verts[i];
            stack.base.pos_x[v] = word(1, i, 0); stack.base.pos_y[v] = word(1, i, 1); stack.base.pos_z[v] = word(1, i, 2);
        }
    } else if (gathered) {
        std::vector<Vec3>& disp = stack.disp[layer_k];
        for (size_t i = 0; i < n_dirty; i++)
            disp[dirty_verts[i]] = { word(1, i, 0), word(1, i, 1), word(1, i, 2) };
    } else if (level == stack.base_level) {
        static std::vector<float> scratch;
        for (const Run& r : runs) {
            if (r.first + r.count > stack.base.vertex_count()) continue;
            scratch.resize((size_t)r.count * 3);
            gpu::read_buffer(*dev, base_ssbo, (uint64_t)r.first * 3 * sizeof(float),
                             (uint64_t)r.count * 3 * sizeof(float), scratch.data());
            for (uint32_t i = 0; i < r.count; i++) {
                uint32_t v = r.first + i;
                stack.base.pos_x[v] = scratch[i*3+0];
                stack.base.pos_y[v] = scratch[i*3+1];
                stack.base.pos_z[v] = scratch[i*3+2];
            }
        }
    } else {
        int k = level - stack.base_level - 1;
        if (k >= 0 && k < (int)stack.disp.size()) {
            std::vector<Vec3>& disp = stack.disp[k];
            for (const Run& r : runs) {
                if (r.first + r.count > disp.size()) continue;
                // Vec3 is 3 contiguous floats; &disp[first] is a float3*count span
                // (mirrors upload_disp_partial's write side).
                gpu::read_buffer(*dev, disp_ssbo, (uint64_t)r.first * 3 * sizeof(float),
                                 (uint64_t)r.count * 3 * sizeof(float), &disp[r.first]);
            }
        }
    }

    cpu_dirty = false;
    if (pulled) pulled->insert(pulled->end(), dirty_verts.begin(), dirty_verts.end());
    clear_dirty(dirty_verts, dirty_flag);

    // User-paced, but it is what an undo across levels, a save or an object switch
    // waits on, and it had never been timed. Quiet for the small everyday flushes.
    if (n_dirty >= 100000) {
        double ms = std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - t0).count();
        std::printf("[mgpu] materialize: %zu verts %s %zu runs, %.1f ms\n",
                    n_dirty, gathered ? "packed from" : "in", runs.size(), ms);
    }
}

void MultiresGPU::trim_scratch(uint32_t vc) {
    const uint64_t keep = (uint64_t)std::max(vc, 1u) * 2u;
    if (snap_pos_capacity > keep) {
        gpu::release_buffer(snap_pos_ssbo);
        snap_pos_capacity = 0;
    }
    // A pending list holds ids still to be materialized; never drop those.
    if (stale_capacity > keep && !stale_pending) {
        gpu::release_buffer(stale_mark_ssbo);
        gpu::release_buffer(stale_list_ssbo);
        stale_capacity = 0;
    }
}

void MultiresGPU::cleanup() {
    gpu::release_buffer(disp_ssbo);
    gpu::release_buffer(frames_ssbo);
    gpu::release_buffer(base_ssbo);
    gpu::release_buffer(snap_pos_ssbo);
    gpu::release_buffer(stale_mark_ssbo);
    gpu::release_buffer(stale_list_ssbo);
    stale_capacity = 0;
    stale_pending = false;
    capacity = base_capacity = snap_pos_capacity = 0;
    level = -1;
    cpu_dirty = false;
    clear_dirty(dirty_verts, dirty_flag);
}
