// Viewport picking (docs/ARCHITECTURE.md §5 "Viewport"): a ray from the editor camera through a window pixel of the
// viewport rectangle, met with the collision (terrain + object colliders -> uid) and the render meshes' triangles
// (mesh index -> "@intro <uid>" / IMF placement), nearest first.
#pragma once

#include "collision/Collision.hpp"
#include "edit/InstanceIndex.hpp"
#include "render/Camera.hpp"
#include "render/Renderer.hpp"
#include "scene/Assets.hpp"

#include <glm/glm.hpp>

#include <functional>
#include <optional>

namespace ou::edit {

struct Ray {
    glm::vec3 origin{0}, dir{1, 0, 0}; // dir unit length
};

// The ray through window pixel `pixel` (from the window's top-left, the scene drawn in `viewport`: FrameOptions::sceneRect)
// for `camera` (its projection at the viewport's aspect). nullopt outside the rectangle or for an empty one.
std::optional<Ray> screenRay(const render::Camera& camera, const render::ScreenRect& viewport, glm::vec2 pixel);

struct PickHit {
    enum class Source : uint8_t { Terrain, Collider, Mesh } source = Source::Terrain;
    float t = 0; // distance along the ray
    glm::vec3 point{0}, normal{0};
    int32_t uid = 0;                // colliders and "@intro" meshes; 0 otherwise
    std::optional<size_t> mesh;     // Source::Mesh
    std::optional<Key> key;         // the instance (InstanceIndex), nullopt for terrain / unknown
};

// Nearest collision hit (CollisionMesh::raycast, terrain and dynamics).
std::optional<PickHit> pickCollision(const collision::CollisionMesh& col, const Ray& ray, float maxDist);
// Nearest render-mesh triangle hit (double-sided; meshes in their bind pose); `accept(meshIndex)` filters (null = all).
std::optional<PickHit> pickMeshes(const scene::SceneData& scene, const Ray& ray, float maxDist,
                                  const std::function<bool(size_t)>& accept = {});
// The nearest of both, its key resolved through `index` (keyForUid / keyForMesh). `scene` may be null.
std::optional<PickHit> pick(const InstanceIndex& index, const collision::CollisionMesh& col, const scene::SceneData* scene,
                            const Ray& ray, float maxDist = 1e6f);

} // namespace ou::edit
