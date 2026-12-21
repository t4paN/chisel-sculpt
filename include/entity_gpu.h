#pragma once
#include "gpu/gpu.h"
#include <cstdint>
#include <memory>

struct MeshTexture;

// A textured mesh's extras on the GPU (an imported glTF): its corner UVs and its
// image. corners == 0 = untextured, drawn by the plain matcap pipeline. `src` is the
// image `tex` holds, kept alive so the identity check can never match a freed one.
struct TexturedGpu {
    gpu::Buffer  uv;            // 2 floats per corner, read-only storage
    gpu::Texture tex;
    std::shared_ptr<const MeshTexture> src;
    gpu::Texture normal;        // the normal map, or one flat texel (WebGPU wants every binding)
    std::shared_ptr<const MeshTexture> normal_src;
    bool normal_made = false;
    uint32_t     corners = 0;
};

// Static display GPU resources for an INACTIVE entity. The active entity is
// drawn from the renderer's working buffers (vbo_*/ebo); every other alive
// entity owns one of these lightweight indexed buffer sets for the viewport
// draw and the entity-id pick pass. Refreshed (dirty) on geometry change or
// when the entity is flushed out of the working set on selection change.
// Seam-owned gpu::Buffers — the draw-time VAO/vertex-layout lives on the
// render pipeline, so there is no per-entity VAO.
struct EntityGpu {
    gpu::Buffer vbo_pos;
    gpu::Buffer vbo_norm;
    gpu::Buffer vbo_mask;
    gpu::Buffer vbo_color;
    gpu::Buffer ebo;
    TexturedGpu textured;
    uint32_t index_count = 0;
    bool dirty = true;       // needs re-upload from entity->mesh
    // Bounding sphere of what these buffers show, for the group hop's cheap "could the
    // cursor be on it?" test (Scene::group_hop_target). Every change to an inactive
    // mesh's surface reaches the screen through upload_display, which clears bound_ok,
    // so the sphere is measured again (O(verts), at a press) only after a real change.
    bool  bound_ok = false;
    float bound_c[3] = {0, 0, 0};
    float bound_r = 0.0f;
    bool  box_ok = false;    // the same surface's bounding box (Scene::frame_all), cleared with it
    Vec3  box_lo, box_hi;
};
