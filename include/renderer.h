#pragma once
#include <glad/glad.h>
#include <vector>
#include "mesh.h"
#include "pose.h"
#include "camera.h"
#include "entity_gpu.h"
#include "gpu/gpu.h"
#include "part_source.h"

struct Renderer {
    // gpu:: seam device (== gpu::gl_device() on GL). All render programs and their
    // buffers are now on the seam (mirrors the compute Seam 2b port).
    gpu::Device gpu_dev;

    // Shared render+compute mesh buffers — owned seam buffers (buffer-ownership
    // migration Step 1). pos/norm carry Vertex|Storage, ebo Index|Storage: the
    // render path binds them as vertex/index buffers, the brush kernels bind them
    // as storage. (The draw-time VAO lives on the render pipeline — no renderer VAO.)
    gpu::Buffer vbo_pos;
    gpu::Buffer vbo_norm;
    // Owned seam buffers (Step 3a). Both carry Vertex|Storage: render binds them as
    // vertex attributes, the brush kernels write them as storage (mask gate / paint).
    // compute.mask_ssbo / color_ssbo alias these; the alias is *refreshed* after every
    // (re)allocation in Scene::bind_active_ (a WebGPU grow makes a new handle — the old
    // set-once GL alias relied on stable-handle realloc, which WebGPU doesn't have).
    gpu::Buffer vbo_mask;      // per-vertex sculpt mask values (0..1)
    gpu::Buffer vbo_color;     // per-vertex albedo the matcap draws: the paint layers'
                               // composite (color_composite writes it during strokes)
    gpu::Buffer ssbo_paint_layer;   // the ACTIVE paint layer = Mesh::color, premultiplied
                                    // RGBA8; what the paint/smooth kernels write and the
                                    // pen-up readback reads. Storage only, never drawn.
    gpu::Buffer vbo_density;   // per-vertex remesh-density field (0..1, 0.5 neutral);
                               // storage-only in practice (never a draw attribute —
                               // the density view colormaps into vbo_color instead)
    gpu::Buffer ebo;

    // Matcap shader — on the gpu:: seam. Loose uniforms (uView/uProj/facing/
    // objMask/paintVisible) become a std140 Params UBO uploaded per draw.
    gpu::RenderPipeline matcap_pipeline;
    gpu::RenderPipeline matcap_inst_pipeline;   // copies (part_source.h)
    gpu::RenderPipeline matcap_ghost_pipeline, matcap_inst_ghost_pipeline;   // the two blended: Cut meshes, Insert's ghost
    bool cut_look = false;      // the next draw_mesh / draw_display is of a Cut mesh
    gpu::Buffer         matcap_ubo;

    // Vertex-paint visibility (1 = show albedo, 0 = plain matcap). Set per frame.
    float paint_visible = 1.0f;

    // Matcap lighting dial (0 = old flat ramp, 1 = keyed/contrasty). Set per frame
    // from InputState::matcap_contrast; the shader lerps between both formulations.
    float matcap_contrast = 1.0f;

    // Faceted shading (0 = smooth vertex normals, 1 = per-facet). Set per frame from
    // InputState::flat_shading. Display only — the screen-buffer pass the brush reads
    // back keeps its smooth world normals, so shading this way cannot change a stroke.
    float flat_shading = 0.0f;

    // Multiplier on deselected objects (InputState::unselected_tint). Set per frame.
    float unselected_tint[3] = { 0.647f, 0.647f, 0.647f };   // #A5A5A5

    // UV mode's bake preview (bake.h): the retopo mesh as a triangle soup wearing the
    // baked maps, drawn in place of the sculpt it was baked from. Its own buffers and
    // textures, re-uploaded only when the bake's serial changes.
    gpu::RenderPipeline baked_pipeline;
    // Textured sculpt: the matcap fetching its vertices by corner (see the shaders).
    gpu::RenderPipeline textured_pipeline;
    TexturedGpu active_textured;   // the active mesh's (its buffers are the vbo_* above)
    gpu::Buffer textured_ubo;      // binding 62: the Texture row's mix
    gpu::Buffer  baked_ubo, baked_pos, baked_nrm, baked_tan, baked_uv;
    gpu::Texture baked_color_tex, baked_normal_tex;
    uint32_t     baked_corners = 0, baked_serial = 0;

    // Entity-id pick pass — on the gpu:: seam. Renders into the shared screen
    // offscreen target writing linear depth (attachment 0) + entity id (attachment
    // 2). The pass spans pick_begin → N×pick_draw → pick_end.
    //
    // Each draw uses its OWN UBO + bind group (a growable pool, indexed by pick_slot).
    // A distinct buffer per draw is mandatory on WebGPU: writeBuffer runs on the queue
    // timeline at submit, so N writes into ONE shared UBO all collapse to the last
    // value — every entity would then read the final id (the old single-pick_ubo bug).
    // The pool persists across picks (picking is user-paced, not a hot path).
    gpu::RenderPipeline         pick_pipeline;
    gpu::RenderPipeline         pick_inst_pipeline;   // copies
    gpu::RenderPass             pick_pass;   // live only between pick_begin and pick_end
    std::vector<gpu::Buffer>    pick_ubos;   // view/proj + entity id, one per draw slot
    std::vector<gpu::BindGroup> pick_bgs;    // parallel to pick_ubos
    std::vector<gpu::BindGroup> pick_inst_bgs;   // the same for pick_inst_pipeline
    uint32_t pick_params_(uint32_t entity_id);   // fills the next slot, returns it
    uint32_t                    pick_slot = 0;
    float                       pick_view[16];
    float                       pick_proj[16];

    // Background shader (gradient) — on the gpu:: seam.
    gpu::RenderPipeline bg_pipeline;
    gpu::Buffer         bg_vbuf;

    // Brush cursor overlay — on the gpu:: seam. Three render pipelines (ring /
    // footprint disc / centre crosshair), each with static camera-independent
    // geometry built once and a std140 Params UBO updated per draw.
    gpu::RenderPipeline cursor_pipeline;
    gpu::RenderPipeline shadow_pipeline;
    gpu::RenderPipeline crosshair_pipeline;
    gpu::Buffer cursor_vbuf;     // unit ring (TriangleStrip)
    gpu::Buffer shadow_vbuf;     // unit disc (Triangles, fan converted to a list)
    gpu::Buffer crosshair_vbuf;  // fixed centre X (Lines)
    gpu::Buffer cursor_ubo;
    gpu::Buffer shadow_ubo;
    gpu::Buffer crosshair_ubo;

    // Debug visualization (wireframe edge overlay) — on the gpu:: seam. Fat-line
    // Triangles pipeline (screen-space ribbon expansion in the vertex stage, AA
    // feather in the fragment stage) + a std140 Params UBO; the edge-pair SSBO
    // is built lazily and bound through the seam.
    gpu::RenderPipeline debug_edge_pipeline;
    gpu::Buffer         debug_edge_ubo;
    gpu::Buffer debug_edge_vbo;    // unique edge-pair SSBO (seam-owned, built lazily)
    uint32_t debug_edge_count;     // u32 entries in it (2 per unique edge)
    uint32_t debug_edge_src_tris;  // tri count it was built from (stale-cache check)
    float    debug_mesh_radius;    // bounding radius at build (zoom-adaptive width)

    // Overlay wire (retopo, seams, UV mode outline): the Y wireframe's ribbon shader fed
    // per segment instead of from the sculpt's edges, so each line carries its own colour,
    // width and pull (world units toward the eye, for the depth test only: a low's chord
    // dips under the curved sculpt it lies on). Queued while the UI is built, drawn by
    // flush_overlay() against the scene's depth, just before the UI pass.
    gpu::RenderPipeline ov_line_depth, ov_line_xray, ov_tri_pipeline;
    gpu::Buffer ov_ubo, ov_seg_buf, ov_tri_buf;
    std::vector<float> ov_xray, ov_depth, ov_tris;   // 10 floats a segment, 5 a fill corner

    // Screen-buffer MRT for the brush pipeline — on the gpu:: seam. A 4-attachment
    // offscreen target (R32F depth / RGB16F normal / R32UI triid / RG16F bary) +
    // depth RBO, shared with the pick pass. The MRT render pipeline writes all four;
    // loose uView/uProj become a std140 view/proj UBO.
    gpu::OffscreenTarget screen_target;
    gpu::RenderPipeline  screen_pipeline;
    gpu::Buffer          screen_ubo;

    // Triangles the screen pass draws. It reads the working mesh buffers by index
    // (no vertex buffers of its own).
    uint32_t screen_tri_count;

    bool initialized;

    Renderer();
    ~Renderer();

    void init();
    void upload_mesh(const Mesh& mesh);
    // Room for a local topology edit (Scene::sync_topology): the working buffers hold at
    // least vc vertices and tc triangles afterwards, the first keep_* of them as they were.
    // From here on a buffer may be bigger than the mesh, so counts come from the mesh and
    // never from `.size`. True = some handle changed, re-point the aliases.
    bool grow_working(uint32_t vc, uint32_t tc, uint32_t keep_vc, uint32_t keep_tc);

    // One-shot GPU-side geometry source for the NEXT upload_mesh (residency
    // dedupe): set right before the scene sync that follows a GPU cascade
    // replay, so pos/norm/ebo fill by GPU→GPU copy from the replay scratch
    // instead of interleave + CPU upload. upload_mesh consumes it whether or
    // not it matches (sizes are re-checked there; mismatch falls back to CPU).
    struct GeometrySource {
        const gpu::Buffer* pos  = nullptr;   // interleaved float3 * vcount
        const gpu::Buffer* norm = nullptr;   // interleaved float3 * vcount
        const gpu::Buffer* ebo  = nullptr;   // uint32 * index_count (exact size)
        uint32_t vcount = 0;
        uint32_t index_count = 0;
        bool valid = false;
    };
    GeometrySource geom_src;
    void set_geometry_source(const gpu::Buffer* pos, const gpu::Buffer* norm,
                             const gpu::Buffer* ebo, uint32_t vcount, uint32_t index_count) {
        geom_src = { pos, norm, ebo, vcount, index_count, true };
    }
    void update_mask(const Mesh& mesh);
    void update_mask_partial(const Mesh& mesh, const std::vector<uint32_t>& dirty_verts);
    void update_density(const Mesh& mesh);
    void update_density_verts(const Mesh& mesh, const std::vector<uint32_t>& verts);
    void update_color(const Mesh& mesh);
    // The pose brush's weights over the mesh (pose_weight_color), into the drawn colours
    // only: the paint itself is untouched and update_color puts it back. show_paint off =
    // plain skin underneath.
    void update_color_pose(const Mesh& mesh, const PoseBinding& bind, bool show_paint, float show);
    float    pose_colors = 0.0f;       // how strongly they show; above 0, drawn even with paint hidden
    uint32_t color_writes = 0;         // ticks whenever vbo_color is refilled from the paint
    void update_color_partial(const Mesh& mesh, const std::vector<uint32_t>& dirty_verts);

    // Partial update: sync dirty vertex positions+normals from CPU mesh to VBOs
    void update_mesh_partial(const Mesh& mesh, const std::vector<uint32_t>& dirty_verts);

    // Scattered update: upload ONLY the listed verts (coalesced into runs of
    // consecutive indices), never the span between them. Used by undo so it
    // touches exactly the affected verts and leaves all others — and their
    // GPU-computed normals — untouched.
    void update_mesh_verts(const Mesh& mesh, const std::vector<uint32_t>& verts);
    void update_mask_verts(const Mesh& mesh, const std::vector<uint32_t>& verts);
    void update_color_verts(const Mesh& mesh, const std::vector<uint32_t>& verts);

    // Screen buffer FBO management
    void create_screen_buffers(int w, int h);
    void resize_screen_buffers(int w, int h);
    void upload_screen_mesh(const Mesh& mesh);

    // Render to screen buffers (call once on pen-down or per frame during stroke)
    void render_screen_buffers(const Camera& cam, int w, int h);

    // Read back screen buffer data for brush operations
    void read_depth_region(int x, int y, int w, int h, float* out);
    void read_normal_region(int x, int y, int w, int h, float* out);
    void read_triid_region(int x, int y, int w, int h, uint32_t* out);
    void read_bary_region(int x, int y, int w, int h, float* out);

    // Cursor-sample plane cache — the in-frame read path for the screen buffers,
    // on BOTH backends. render_screen_buffers kicks an async full-plane read of
    // depth/normal/triid and every sample_* indexes the CPU copy (false = cache not
    // landed yet / out of bounds — caller keeps its last value or skips the dab).
    // poll_plane_reads() lands it a frame or two later on WebGPU and GL/Windows (a
    // blocking read is a full GPU sync, a fatal suspend on web, and ~235 ms of frozen
    // frame on GL/Intel Windows); GL elsewhere reads synchronously (14.5 ms on Mesa)
    // and lands it the same frame — see gl_backend.cpp read_target_region_async. One full-screen read per refresh instead of 4–5
    // glReadPixels stalls per dab (which is what set_anchor used to cost, see
    // dab-readback-perf-handoff.md).
    void poll_plane_reads();                          // call once per frame
    bool sample_depth(int x, int y, float* out);      // attachment 0, linear distance

    // Sub-pixel depth at a float cursor. sample_depth's nearest tap quantises the
    // unprojected anchor onto pixel centres, and on a surface tilted away from the
    // viewer that error is amplified along the surface by 1/cos(tilt) — several
    // percent of the brush radius, re-rolled every dab, which reads as a wobbling
    // stroke. Bilinear removes it.
    //
    // max_spread guards the interpolation: across a depth discontinuity (a
    // silhouette, or the far wall of an existing groove) a blend of the 2x2 lands on
    // NEITHER surface, so if the tap spread exceeds it we return the nearest tap
    // instead. Pass the dab's world radius scaled small; <= 0 guards only
    // against the empty background.
    bool sample_depth_bilinear(float fx, float fy, float* out, float max_spread);
    bool sample_normal(int x, int y, float out[3]);   // attachment 1, raw normal texel
    bool sample_triid(int x, int y, uint32_t* out);   // attachment 2
    // Falloff-weighted average of the normal texels inside radius_px of (cx, cy) —
    // the true area normal, as opposed to the single-texel normal sample_normal
    // returns. Background texels (zero-length normal) are skipped, so a dab hanging
    // off the silhouette still averages only what it actually covers. Returns false
    // if nothing on-model was hit; the caller then keeps the point normal.
    // Disc-averaged surface sample around a cursor pixel (centre-weighted, on-model
    // texels only, same pen-down plane cache as sample_normal/depth). Always fills
    // out[3] with the averaged normal. When out_avg is non-null, additionally reads
    // the depth attachment and fills {avg_px, avg_py, avg_depth} — the weighted mean
    // screen position + linear depth of the sampled surface, for unprojecting an
    // area-averaged anchor (Clay's deposition plane).
    bool sample_area_normal(int cx, int cy, int radius_px, float out[3],
                            float out_avg[3] = nullptr);
    std::vector<float>    plane_depth;
    std::vector<float>    plane_norm;                 // 3 floats per pixel
    std::vector<uint32_t> plane_triid;
    int  plane_w = 0, plane_h = 0;                    // dims of the landed planes
    int  plane_kick_w = 0, plane_kick_h = 0;          // dims of the in-flight kick
    gpu::ReadTicket plane_tk[3] = {0, 0, 0};
    bool plane_pending = false;
    bool plane_split_ok = false;   // Windows GL lands the planes one per frame; all three ok
    float plane_cam_key[10] = {};  // camera + size of the last plane kick
    // Set by the caller right before a refresh that only the mesh changed (a stroke
    // commit): the current planes stay readable until the new ones land, if the camera
    // and size are unchanged. One-shot. See render_screen_buffers.
    bool keep_planes_next_kick = false;
    bool plane_valid   = false;

    void draw_background(int w, int h);
    // Fill + upload the matcap Params UBO (camera + per-draw flags); shared by
    // draw_mesh and draw_display.
    void upload_matcap_params(const Camera& cam, int w, int h, bool selected);
    // tex_mix: a textured mesh's Texture row (PaintLayerStack::texture_mix), 0 = hidden.
    void draw_mesh(const Camera& cam, int w, int h, uint32_t index_count,
                    bool selected, float tex_mix = 1.0f);
    // Corner UVs + texture for a mesh that has both, else back to untextured. Only on
    // a full upload: a stroke moves vertices, never UVs.
    void upload_textured(TexturedGpu& t, const Mesh& mesh);
    void free_textured(TexturedGpu& t);
    // The textured twin of the matcap draw, from those buffers. False = not textured
    // (or not drawable), and the caller draws the plain way.
    bool draw_textured(const Camera& cam, int w, int h, TexturedGpu& t, const gpu::Buffer& idx,
                       const gpu::Buffer& pos, const gpu::Buffer& nrm, const gpu::Buffer& mask,
                       const gpu::Buffer& col, uint32_t index_count, bool selected, float tex_mix);

    // Per-entity static display buffers (inactive entities).
    void upload_display(EntityGpu& g, const Mesh& mesh);
    void free_display(EntityGpu& g);
    // Copies of one source: upload_copies hands over where they are, then one draw shows them all.
    void upload_copies(PartSource::Batch& b, const std::vector<CopyGpu>& now);
    void draw_copies(const Camera& cam, PartSource& s, int w, int h, bool ghosts);
    void free_part(PartSource& s);   // its GPU buffers
    void draw_display(const Camera& cam, EntityGpu& g, int w, int h, bool selected,
                      float tex_mix = 1.0f);

    // Bake preview: upload_baked is a no-op while `serial` is the one it holds; a null
    // map gets a neutral 1x1 stand-in. draw_baked draws it depth-tested into the scene.
    void upload_baked(uint32_t serial, const float* pos, const float* nrm, const float* tan,
                      const float* uv, uint32_t corners, int res,
                      const uint8_t* color_rgba, const uint8_t* normal_rgba);
    void draw_baked(const Camera& cam, int w, int h, bool use_normal, bool use_color, bool flip_green);

    // Entity-id pick pass. Draw all entities (active working VAO + inactive
    // display VAOs) into the screen FBO writing linear depth (attachment 0) and
    // a per-draw entity id (attachment 2). Read back with read_id_region (id)
    // and read_depth_region (depth → unproject for insert).
    void pick_begin(const Camera& cam, int w, int h);
    void pick_draw(uint32_t entity_id, const gpu::Buffer& pos_vbo, const gpu::Buffer& ebo, uint32_t index_count);
    void pick_copies(PartSource& s);
    void pick_end();
    void read_id_region(int x, int y, int w, int h, uint32_t* out);
    // Hardness sets the ring's tint, strength its weight. `tint` (rgb) overrides the
    // hardness tint: a mode's own colour (retopo's green).
    void draw_cursor(const Camera& cam, float cx, float cy, float radius,
                     float nx, float ny, float nz, float hardness, float strength,
                     int w, int h, bool on_model, const float* tint = nullptr);
    // Symmetry lobe marker: the centre crosshair only, in the inverse of the
    // brush tint. Caller supplies the already-projected screen position of the
    // mirrored anchor (main.cpp), since only it knows the mirror plane.
    void draw_mirror_cursor(float cx, float cy, float hardness, float alpha,
                            int w, int h);

    // Overlay wire and fills, queued for flush_overlay (see ov_line_depth). rgba is an
    // ImU32 (IM_COL32 order). xray: drawn over everything, under the depth-tested lines.
    // Fills are depth tested, under all lines. Drawn in the order queued within a kind.
    void overlay_line(const Vec3& a, const Vec3& b, uint32_t rgba, float width_px, float pull, bool xray);
    void overlay_tri(const Vec3& a, const Vec3& b, const Vec3& c, uint32_t rgba, float pull);
    void flush_overlay(const Camera& cam, int w, int h);

    // Debug visualization
    void draw_debug_mesh(const Camera& cam, const Mesh& mesh, int w, int h);
    void invalidate_debug_mesh() { debug_edge_count = 0; debug_edge_src_tris = 0; }
};
