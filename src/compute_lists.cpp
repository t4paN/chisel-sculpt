// compute_lists.cpp — moving only the listed elements between the CPU and the GPU.
//
// A stroke touches thousands of vertices in a mesh of millions. list_gather packs the
// touched ones so one small read brings them down; list_scatter takes one small upload
// to their places; adjacency_splice edits the vertex -> triangle table in place of a
// re-upload. Both backends pay a fixed price per read or write call, so scattered ids
// go through one packed buffer, never through many small calls.
#include "compute.h"
#include "mesh.h"
#include "gpu_shaders_generated.h"
#include <algorithm>
#include <cstdio>

namespace {
// 16-byte std140 block, byte-identical to list_gather / list_scatter.{comp,wgsl}'s Params.
struct ListParamsGPU { uint32_t count, stride, base, _pad; };
static_assert(sizeof(ListParamsGPU) == 16, "list Params UBO must be 16 bytes");
// 16-byte std140 block, byte-identical to adjacency_splice.{comp,wgsl}'s Params.
struct SpliceParamsGPU { uint32_t changed, vertex_count, list_count, _pad; };
static_assert(sizeof(SpliceParamsGPU) == 16, "adjacency_splice Params UBO must be 16 bytes");

// Make `b` hold at least `bytes` (contents lost when it grows).
void ensure_bytes(gpu::Device& dev, gpu::Buffer& b, uint64_t bytes) {
    if (b.handle && b.size >= bytes) return;
    const uint64_t limit = gpu::device_limits().max_storage_binding_size;
    const uint64_t roomy = std::max<uint64_t>((bytes + bytes / 2) & ~3ull, 64u * 1024u);
    gpu::release_buffer(b);
    b = gpu::create_buffer(dev, nullptr, std::max(bytes, std::min(roomy, limit)), gpu::Usage::Storage);
}
}  // namespace

bool ComputeState::init_lists() {
    if (!supported) return false;
    const gpu::BindEntry gather[] = {
        { BIND_LIST_IDS,    gpu::Bind::StorageRead,      0 },
        { BIND_LIST_PACKED, gpu::Bind::StorageReadWrite, 0 },
        { BIND_LIST_FULL,   gpu::Bind::StorageRead,      0 },
        { BIND_PARAMS,      gpu::Bind::Uniform,          sizeof(ListParamsGPU) },
    };
    list_gather_pipeline = gpu::create_compute_pipeline(gpu_dev, gpu::embedded_shader("list_gather"), gather, 4);
    const gpu::BindEntry scatter[] = {
        { BIND_LIST_IDS,    gpu::Bind::StorageRead,      0 },
        { BIND_LIST_PACKED, gpu::Bind::StorageRead,      0 },
        { BIND_LIST_FULL,   gpu::Bind::StorageReadWrite, 0 },
        { BIND_PARAMS,      gpu::Bind::Uniform,          sizeof(ListParamsGPU) },
    };
    list_scatter_pipeline = gpu::create_compute_pipeline(gpu_dev, gpu::embedded_shader("list_scatter"), scatter, 4);
    const gpu::BindEntry splice[] = {
        { BIND_ADJACENCY_OFFSET,     gpu::Bind::StorageRead,      0 },
        { BIND_ADJACENCY_LIST,       gpu::Bind::StorageRead,      0 },
        { BIND_LIST_PACKED,          gpu::Bind::StorageRead,      0 },
        { BIND_ADJACENCY_OUT_OFFSET, gpu::Bind::StorageReadWrite, 0 },
        { BIND_ADJACENCY_OUT_LIST,   gpu::Bind::StorageReadWrite, 0 },
        { BIND_PARAMS,               gpu::Bind::Uniform,          sizeof(SpliceParamsGPU) },
    };
    adjacency_splice_pipeline = gpu::create_compute_pipeline(gpu_dev, gpu::embedded_shader("adjacency_splice"), splice, 6);
    if (!list_gather_pipeline.handle || !list_scatter_pipeline.handle || !adjacency_splice_pipeline.handle) {
        std::printf("[compute] list pipelines failed to compile (whole-buffer transfers instead)\n");
        gpu::release_compute_pipeline(list_gather_pipeline);
        gpu::release_compute_pipeline(list_scatter_pipeline);
        gpu::release_compute_pipeline(adjacency_splice_pipeline);
        return false;
    }
    list_ubo = gpu::create_buffer(gpu_dev, nullptr, sizeof(ListParamsGPU), gpu::Usage::Uniform);
    std::printf("[compute] list gather / scatter / adjacency splice pipelines compiled\n");
    return true;
}

void ComputeState::release_lists() {
    gpu::release_compute_pipeline(list_gather_pipeline);
    gpu::release_compute_pipeline(list_scatter_pipeline);
    gpu::release_compute_pipeline(adjacency_splice_pipeline);
    gpu::release_buffer(list_ubo);
    gpu::release_buffer(list_ids_ssbo);
    gpu::release_buffer(list_packed_ssbo);
    gpu::release_buffer(adjacency_spare_offset);
    gpu::release_buffer(adjacency_spare_list);
}

void ComputeState::list_upload_ids(const uint32_t* ids, uint32_t n) {
    ensure_bytes(gpu_dev, list_ids_ssbo, (uint64_t)n * sizeof(uint32_t));
    gpu::write_buffer(gpu_dev, list_ids_ssbo, 0, ids, (uint64_t)n * sizeof(uint32_t));
}

void ComputeState::list_dispatch(gpu::ComputePipeline& pipe, const gpu::Buffer& full, uint32_t stride,
                                 uint32_t n, uint32_t base) {
    const ListParamsGPU u = { n, stride, base, 0 };
    gpu::write_buffer(gpu_dev, list_ubo, 0, &u, sizeof(u));
    const gpu::BindBufferEntry bg[] = {
        { BIND_LIST_IDS,    &list_ids_ssbo,    list_ids_ssbo.size },
        { BIND_LIST_PACKED, &list_packed_ssbo, list_packed_ssbo.size },
        { BIND_LIST_FULL,   &full,             full.size },
        { BIND_PARAMS,      &list_ubo,         sizeof(u) },
    };
    gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, pipe, bg, 4);
    gpu::ComputeBatch b = gpu::begin_compute(gpu_dev);
    gpu::dispatch_1d(b, pipe, grp, (n + 255u) / 256u);
    gpu::submit(b);
    gpu::release_bind_group(grp);
}

gpu::ReadTicket ComputeState::gather_async(const gpu::Buffer& src, uint32_t stride,
                                           const uint32_t* ids, uint32_t n) {
    if (!has_lists() || !src.handle || n == 0) return 0;
    const uint64_t bytes = (uint64_t)n * stride * sizeof(uint32_t);
    list_upload_ids(ids, n);
    ensure_bytes(gpu_dev, list_packed_ssbo, bytes);
    list_dispatch(list_gather_pipeline, src, stride, n, 0);
    // The copy to staging is queued behind the dispatch, so the ids and the packed
    // buffer are free for the next gather as soon as this returns.
    return gpu::read_buffer_async(gpu_dev, list_packed_ssbo, 0, bytes);
}

bool ComputeState::gather_read(const GatherSource* srcs, uint32_t src_count, const uint32_t* ids,
                               uint32_t n, uint32_t* out) {
    if (!has_lists() || n == 0) return false;
    uint32_t words = 0;
    for (uint32_t s = 0; s < src_count; s++) {
        if (!srcs[s].buf || !srcs[s].buf->handle) return false;
        words += srcs[s].stride;
    }
    const uint64_t bytes = (uint64_t)n * words * sizeof(uint32_t);
    if (bytes > gpu::device_limits().max_storage_binding_size) return false;
    list_upload_ids(ids, n);
    ensure_bytes(gpu_dev, list_packed_ssbo, bytes);
    uint32_t base = 0;
    for (uint32_t s = 0; s < src_count; s++) {
        list_dispatch(list_gather_pipeline, *srcs[s].buf, srcs[s].stride, n, base);
        base += n * srcs[s].stride;
    }
    gpu::barrier(gpu_dev);
    gpu::read_buffer(gpu_dev, list_packed_ssbo, 0, bytes, out);
    return true;
}

void ComputeState::scatter_begin(const uint32_t* ids, uint32_t n) {
    list_scatter_n = n;
    if (n) list_upload_ids(ids, n);
}

void ComputeState::scatter_write(const gpu::Buffer& dst, uint32_t stride, const void* packed) {
    if (!list_scatter_n || !dst.handle) return;
    if (packed) {
        const uint64_t bytes = (uint64_t)list_scatter_n * stride * sizeof(uint32_t);
        ensure_bytes(gpu_dev, list_packed_ssbo, bytes);
        gpu::write_buffer(gpu_dev, list_packed_ssbo, 0, packed, bytes);
    }
    list_dispatch(list_scatter_pipeline, dst, stride, list_scatter_n, 0);
}

bool ComputeState::splice_adjacency(const AdjacencySplice& s) {
    if (!has_lists() || !adjacency_offset_ssbo.handle || !adjacency_list_ssbo.handle
        || adjacency_vertex_count != s.vc0) return false;
    const uint64_t off_bytes  = ((uint64_t)s.vc1 + 1) * sizeof(uint32_t);
    const uint64_t list_bytes = (uint64_t)s.list1 * sizeof(uint32_t);
    const uint64_t edit_bytes = (uint64_t)s.edit.size() * sizeof(uint32_t);
    const uint64_t limit = gpu::device_limits().max_storage_binding_size;
    if (s.edit.empty() || off_bytes > limit || list_bytes > limit || edit_bytes > limit) return false;

    // Two of each: the kernel can't slide a table onto itself. The old pair is the next
    // edit's destination, so a run of strokes allocates once and then swaps.
    auto room = [&](gpu::Buffer& b, uint64_t bytes) {
        if (b.handle && b.size >= bytes) return;
        gpu::release_buffer(b);
        b = gpu::create_buffer(gpu_dev, nullptr, std::max<uint64_t>(bytes, std::min<uint64_t>(bytes + bytes / 8, limit) & ~3ull),
                               gpu::Usage::Storage);
    };
    room(adjacency_spare_offset, off_bytes);
    room(adjacency_spare_list, list_bytes);
    ensure_bytes(gpu_dev, list_packed_ssbo, edit_bytes);
    gpu::write_buffer(gpu_dev, list_packed_ssbo, 0, s.edit.data(), edit_bytes);

    const SpliceParamsGPU u = { s.changed, s.vc1, s.list1, 0 };
    gpu::write_buffer(gpu_dev, list_ubo, 0, &u, sizeof(u));
    const gpu::BindBufferEntry bg[] = {
        { BIND_ADJACENCY_OFFSET,     &adjacency_offset_ssbo,  adjacency_offset_ssbo.size },
        { BIND_ADJACENCY_LIST,       &adjacency_list_ssbo,    adjacency_list_ssbo.size },
        { BIND_LIST_PACKED,          &list_packed_ssbo,       list_packed_ssbo.size },
        { BIND_ADJACENCY_OUT_OFFSET, &adjacency_spare_offset, adjacency_spare_offset.size },
        { BIND_ADJACENCY_OUT_LIST,   &adjacency_spare_list,   adjacency_spare_list.size },
        { BIND_PARAMS,               &list_ubo,               sizeof(u) },
    };
    gpu::BindGroup grp = gpu::create_bind_group(gpu_dev, adjacency_splice_pipeline, bg, 6);
    gpu::ComputeBatch b = gpu::begin_compute(gpu_dev);
    gpu::dispatch_1d(b, adjacency_splice_pipeline, grp, (s.vc1 + 1u + 255u) / 256u);
    gpu::submit(b);
    gpu::release_bind_group(grp);
    std::swap(adjacency_offset_ssbo, adjacency_spare_offset);
    std::swap(adjacency_list_ssbo, adjacency_spare_list);
    adjacency_vertex_count = s.vc1;
    return true;
}
