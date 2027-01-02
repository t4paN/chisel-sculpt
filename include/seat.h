#pragma once
#include "mesh.h"
#include <cstdint>
#include <vector>

struct Camera;

// Seating a part on what's under the pointer (Insert). One pixel's normal on a detailed sculpt points anywhere, so
// the seat is a plane fitted to a patch of the depth picture about as big as the part.

// What the pick pass drew, read back once per view: linear depth and entity id per pixel, top row first.
struct DepthView {
    int w = 0, h = 0;
    std::vector<float>    depth;
    std::vector<uint32_t> id;      // 0 = nothing there
};

struct Seat {
    Vec3     p = {0, 0, 0};        // on the plane, under the pointer
    Vec3     n = {0, 0, 1};        // out of the surface
    uint32_t host = 0;             // the mesh it's on, 0 = off the model
};

// The world point seen at (mx, my) at this linear depth.
Vec3 seat_unproject(const Camera& cam, float mx, float my, int w, int h, float depth);
// Where the pointer's ray meets a plane. False when it runs along it, or meets it behind the eye.
bool seat_ray_plane(const Camera& cam, float mx, float my, int w, int h, const Vec3& p, const Vec3& n, Vec3& out);

// The seat under the pointer for a part `radius` across from its middle. Samples on another mesh or past a jump in
// depth are left out. Off the model: the orbit target's plane, facing the camera.
Seat seat_fit(const DepthView& v, const Camera& cam, float mx, float my, float radius);

// Twist 0 points a part's X along this, level where it can be.
Vec3 seat_tangent(const Vec3& n);
// Part space (+Y up, `base` the height that touches the surface) onto a seat: turned by `twist` about the normal,
// scaled by `size`, pushed in by `sink` (world units).
void seat_matrix(const Seat& s, float twist, float size, float base, float sink, float m[12]);
