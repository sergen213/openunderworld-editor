#include "editor/EditorCamera.hpp"

#include <algorithm>
#include <cmath>

namespace ou::editor {
namespace {
constexpr float kPitchLimit = 1.5533f; // 89 degrees
render::Camera angles(float yaw, float pitch) {
    render::Camera c;
    c.yaw = yaw, c.pitch = pitch;
    return c;
}
} // namespace

glm::vec3 EditorCamera::forward() const { return angles(yaw, pitch).forward(); }
glm::vec3 EditorCamera::right() const { return angles(yaw, pitch).right(); }

void EditorCamera::lookAt(glm::vec3 eye, glm::vec3 target) {
    render::Camera c;
    c.position = eye;
    c.lookAt(target);
    position = eye, yaw = c.yaw, pitch = std::clamp(c.pitch, -kPitchLimit, kPitchLimit);
    if (const float d = glm::distance(eye, target); d > 1) orbitDistance = d;
}

void EditorCamera::look(glm::vec2 pixels, float sensitivity) {
    yaw -= pixels.x * sensitivity;
    pitch = std::clamp(pitch - pixels.y * sensitivity, -kPitchLimit, kPitchLimit);
}

void EditorCamera::fly(glm::vec3 axes, float seconds) {
    position += (right() * axes.x + forward() * axes.y + glm::vec3(0, 0, 1) * axes.z) * speed * seconds;
}

void EditorCamera::pan(glm::vec2 pixels, float viewportHeight) {
    // world units per pixel on the pivot plane
    const float perPixel = 2 * orbitDistance * std::tan(glm::radians(fovDeg) / 2) / std::max(1.0f, viewportHeight);
    const glm::vec3 up = glm::normalize(glm::cross(right(), forward()));
    position += (-right() * pixels.x + up * pixels.y) * perPixel;
}

void EditorCamera::orbit(glm::vec2 pixels, float sensitivity) {
    const glm::vec3 p = pivot();
    look(pixels, sensitivity);
    position = p - forward() * orbitDistance;
}

void EditorCamera::dolly(float steps) {
    const float move = std::min(orbitDistance * 0.125f * steps, orbitDistance - 10.0f);
    position += forward() * move;
    orbitDistance = std::max(10.0f, orbitDistance - move);
}

void EditorCamera::scaleSpeed(float steps) { speed = std::clamp(speed * std::pow(1.25f, steps), kMinSpeed, kMaxSpeed); }

render::Camera EditorCamera::camera(const render::Camera& game) const {
    render::Camera c = game;
    c.position = position, c.yaw = yaw, c.pitch = pitch, c.verticalFovDeg = fovDeg, c.up = {0, 0, 1};
    return c;
}

} // namespace ou::editor
