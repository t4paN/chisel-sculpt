#pragma once
#include <cstdint>
#include <memory>
#include <vector>
#include "mesh.h"
#include "seat.h"

class Scene;
struct PartSource;
struct Renderer;
struct InputState;
struct Camera;
struct BrushStroke;
struct GLFWwindow;

// Insert: places parts on the model, one press each, until Esc.
//
// A ghost stands under the pointer on the surface (seat.h). Press plants it; dragging away from the spot sizes it and
// around the spot turns it; release leaves it there. A plain click repeats the last size and twist. Ctrl places it as
// Cut. With Mirror on it goes in with its twin, or snaps to the middle when it's close. Each is a copy of one shared
// mesh (part_source.h), so the mesh being worked on stays bound and stamping uploads nothing.
//
// tick() runs every frame whatever the mode, so leaving Insert puts the ghost away.
class InsertController {
public:
    InsertController(Scene& scene, Renderer& renderer);

    void tick(InputState& input, Camera& camera, float mesh_radius, bool app_idle, int win_w, int win_h,
              bool& screen_buffers_dirty);

private:
    struct Placed { float m[12]; bool pair = false; uint32_t host = 0; };
    std::shared_ptr<PartSource> shape_source_(const InputState& input);
    void   look_(const Camera& cam, int w, int h, bool& screen_buffers_dirty);   // view_ up to date
    Placed place_(const PartSource& s, const InputState& input) const;           // the part in hand, as it would go in

    std::shared_ptr<PartSource> shape_[6];   // one per kind, made once, kept while the app runs

    DepthView view_;
    std::vector<float> view_key_;            // the camera and scene it was drawn from

    Seat  seat_;
    bool  held_ = false;       // pressed down
    bool  sizing_ = false;     // dragged far enough to mean it
    bool  dead_ = false;       // Esc with the button down: nothing until it's up
    float press_x_ = 0, press_y_ = 0;
    float size_ = 0.0f;        // the last part's, and the next one's. 0 = none yet
    float twist_ = 0.0f;
    float sink_ = 0.0f;        // share of the size it's pushed in by; the wheel
    float was_size_ = 0, was_twist_ = 0, was_sink_ = 0;   // at the press, for Esc

    Scene&    scene_;
    Renderer& renderer_;
};
