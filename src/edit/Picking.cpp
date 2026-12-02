#include "edit/Picking.hpp"

#include <glm/gtc/type_ptr.hpp>

#include <cmath>

namespace ou::edit {

std::optional<Ray> screenRay(const render::Camera& camera, const render::ScreenRect& viewport, glm::vec2 pixel) {
    if (viewport.width <= 0 || viewport.height <= 0) return std::nullopt;
    const glm::vec2 local = pixel - glm::vec2(viewport.x, viewport.y);
    if (local.x < 0 || local.y < 0 || local.x > float(viewport.width) || local.y > float(viewport.height)) return std::nullopt;
    const glm::vec2 ndc(2 * local.x / float(viewport.width) - 1, 1 - 2 * local.y / float(viewport.height));
    render::Camera c = camera;
    c.jitter = glm::vec2(0), c.clipPlane = glm::vec4(0); // the picking ray ignores upscaler jitter and reflection clips
    const glm::mat4 inv = glm::inverse(c.projection(float(viewport.width) / float(viewport.height)) * c.view());
    const glm::vec4 n = inv * glm::vec4(ndc, -1, 1), f = inv * glm::vec4(ndc, 1, 1); // GL clip depth -1 .. 1 (glm::perspective)
    const glm::vec3 a = glm::vec3(n) / n.w, b = glm::vec3(f) / f.w;
    return Ray{camera.position, glm::normalize(b - a)};
}

std::optional<PickHit> pickCollision(const collision::CollisionMesh& col, const Ray& ray, float maxDist) {
    const auto hit = col.raycast(ray.origin, ray.dir, maxDist);
    if (!hit) return std::nullopt;
    PickHit p;
    p.t = hit->t, p.point = hit->point, p.normal = hit->normal;
    if (hit->dynamic >= 0) p.source = PickHit::Source::Collider, p.uid = col.dynamics[size_t(hit->dynamic)].id;
    return p;
}

std::optional<PickHit> pickMeshes(const scene::SceneData& scene, const Ray& ray, float maxDist, const std::function<bool(size_t)>& accept) {
    std::optional<PickHit> best;
    float bestT = maxDist;
    for (size_t m = 0; m < scene.meshes.size(); ++m) {
        if (accept && !accept(m)) continue;
        const auto& mesh = scene.meshes[m];
        const glm::mat4 t = glm::make_mat4(mesh.transform);
        const glm::mat4 inv = glm::inverse(t);
        // model-space ray with the world direction's length: its parameter stays the world distance (affine transform)
        const glm::vec3 o(inv * glm::vec4(ray.origin, 1)), d(inv * glm::vec4(ray.dir, 0));
        const auto vert = [&](uint32_t i) { const auto& v = mesh.vertices[i].position; return glm::vec3(v[0], v[1], v[2]); };
        for (size_t k = 0; k + 2 < mesh.indices.size(); k += 3) {
            const uint32_t i0 = mesh.indices[k], i1 = mesh.indices[k + 1], i2 = mesh.indices[k + 2];
            if (i0 >= mesh.vertices.size() || i1 >= mesh.vertices.size() || i2 >= mesh.vertices.size()) continue;
            const glm::vec3 a = vert(i0), e1 = vert(i1) - a, e2 = vert(i2) - a; // Moller-Trumbore
            const glm::vec3 p = glm::cross(d, e2);
            const float det = glm::dot(e1, p);
            if (std::abs(det) < 1e-12f) continue;
            const float invDet = 1 / det;
            const glm::vec3 s = o - a;
            const float u = glm::dot(s, p) * invDet;
            if (u < 0 || u > 1) continue;
            const glm::vec3 q = glm::cross(s, e1);
            const float v = glm::dot(d, q) * invDet;
            if (v < 0 || u + v > 1) continue;
            const float hitT = glm::dot(e2, q) * invDet;
            if (hitT < 0 || hitT >= bestT) continue;
            bestT = hitT;
            PickHit h;
            h.source = PickHit::Source::Mesh, h.t = hitT, h.mesh = m, h.point = ray.origin + ray.dir * hitT;
            glm::vec3 nrm = glm::normalize(glm::transpose(glm::inverse(glm::mat3(t))) * glm::cross(e1, e2));
            if (glm::dot(nrm, ray.dir) > 0) nrm = -nrm; // facing the ray
            h.normal = nrm;
            h.uid = introUidOfMesh(mesh.origin).value_or(0);
            best = h;
        }
    }
    return best;
}

std::optional<PickHit> pick(const InstanceIndex& index, const collision::CollisionMesh& col, const scene::SceneData* scene,
                            const Ray& ray, float maxDist) {
    auto best = pickCollision(col, ray, maxDist);
    if (scene)
        if (auto m = pickMeshes(*scene, ray, best ? best->t : maxDist); m && (!best || m->t < best->t)) best = m;
    if (!best) return best;
    if (best->mesh) best->key = index.keyForMesh(*best->mesh);
    if (!best->key && best->uid) best->key = index.keyForUid(best->uid);
    return best;
}

} // namespace ou::edit
