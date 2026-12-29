#pragma once
#include <cstdint>
#include <string>
#include <vector>

// UV mode's exports (key 9): the layout as a picture to paint over, and the lows as a
// model with their baked textures (OBJ + MTL, STL, or a GLB that carries them inside).
// Every export takes the meshes the UV panel shows: the active one and the rest of the
// selection, each with a layout made for it as it is now.

struct Mesh;
struct RetopoMesh;
struct UvLayout;
struct BakeResult;

struct UvExportPart {
    uint32_t          id;
    std::string       name;   // the mesh's name as a file / object name part
    const RetopoMesh* rm;
    const UvLayout*   uv;     // nullptr = no current layout (the model goes without UVs)
};

// The layout at size x size, RGBA, transparent where no island is. With fill, each
// island in its mesh's shade (as the UV panel shows it), half see-through; the wire is
// every face edge, wire_px thick, near-black. Row 0 = v 1 (the top, as a PNG).
std::vector<uint8_t> uv_map_rgba(const std::vector<UvExportPart>& parts, int size,
                                 float wire_px, bool fill);
bool uv_map_write_png(const std::vector<UvExportPart>& parts, int size, float wire_px,
                      bool fill, const char* path);

// Baked maps for a .glb to carry, as PNG bytes; empty = none. Lows sharing an atlas point at one of these.
struct GlbMaps { std::vector<uint8_t> color_png, normal_png; };
// One mesh of a .glb: a sculpt, or a low with its layout and maps (each may be null).
struct GlbPart {
    std::string       name;   // <mesh>-HI / <mesh>-LO, so Chisel reads a pair back as a sculpt and its retopo
    const Mesh*       sculpt = nullptr;
    const RetopoMesh* low = nullptr;
    const UvLayout*   uv = nullptr;
    const GlbMaps*    maps = nullptr;
};
// One binary glTF: a node + mesh each, all triangles. Lows: smooth normals as the bake used them, UVs,
// faces fanned from their first corner (as the bake and OBJ readers do), the baked maps. Sculpts: their
// normals, the paint shown as vertex colours, an imported texture and normal map on its UVs.
bool glb_write(const char* path, const std::vector<GlbPart>& parts);
