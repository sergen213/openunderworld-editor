// The editor's viewport camera (docs/ARCHITECTURE.md §5): fly (RMB + WASD/QE, wheel = speed), pan (MMB), orbit around a
// pivot (Alt + LMB), dolly (wheel). World units, Z up (the game's frame). Render only: never read by a tick.
#pragma once

#include <glm/glm.hpp>

#include "render/Camera.hpp"

namespace ou::editor {

struct EditorCamera {
    glm::vec3 position{0};
    float yaw = 0, pitch = 0; // radians; yaw 0 looks along +X, pitch > 0 up
    float speed = 2000;       // units per second (wheel while flying scales it)
    float fovDeg = 60;
    float orbitDistance = 1000; // pivot = position + forward * orbitDistance

    static constexpr float kMinSpeed = 50, kMaxSpeed = 64000;

    glm::vec3 forward() const;
    glm::vec3 right() const; // horizontal
    glm::vec3 pivot() const { return position + forward() * orbitDistance; }
    void lookAt(glm::vec3 eye, glm::vec3 target);
    // Mouse look by `pixels` (x right, y down), radians per pixel `sensitivity`; pitch stays within +-89 degrees.
    void look(glm::vec2 pixels, float sensitivity = 0.0035f);
    // Fly by `axes` (x right, y forward, z up; each -1..1) for `seconds` at `speed`.
    void fly(glm::vec3 axes, float seconds);
    // Pan in the view plane by `pixels`, scaled so the pivot plane follows the cursor at `viewportHeight` pixels.
    void pan(glm::vec2 pixels, float viewportHeight);
    // Orbit the pivot by `pixels` (the pivot stays put).
    void orbit(glm::vec2 pixels, float sensitivity = 0.0035f);
    // Move along the view by `steps` wheel notches (an eighth of the pivot distance each, never through the pivot).
    void dolly(float steps);
    // One wheel notch while flying: speed x 1.25 or / 1.25.
    void scaleSpeed(float steps);
    render::Camera camera(const render::Camera& game) const; // game's near / far kept
};

} // namespace ou::editor
