#include "edit/MeshInspection.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace ou::edit {

MeshStats meshStats(const scene::MeshData& m) {
    MeshStats s;
    s.vertices = m.vertices.size(), s.indices = m.indices.size(), s.triangles = m.indices.size() / 3;
    s.submeshes = m.submeshes.size(), s.skinned = !m.skin.empty(), s.skeleton = m.skeleton;
    s.lodNear = m.lodNear, s.lodFar = m.lodFar;
    if (!m.vertices.empty()) {
        s.min = s.max = glm::vec3(m.vertices[0].position[0], m.vertices[0].position[1], m.vertices[0].position[2]);
        for (const auto& v : m.vertices) {
            const glm::vec3 p(v.position[0], v.position[1], v.position[2]);
            if (std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z)) s.min = glm::min(s.min, p), s.max = glm::max(s.max, p);
        }
    }
    std::set<uint16_t> bones;
    for (const auto& w : m.skin)
        for (int i = 0; i < 4; ++i)
            if (w.weight[i]) bones.insert(w.bone[i]);
    s.influencedBones = bones.size();
    return s;
}

std::vector<AttributeRange> attributeRanges(const scene::MeshData& m) {
    std::vector<AttributeRange> out{{"position", 3}, {"normal", 3}, {"tangent", 3}, {"binormal", 3},
                                    {"uv", 2},       {"uv1", 2},    {"color", 4},   {"color0", 4}};
    const auto bytes = [](uint32_t c) {
        return glm::vec4(float(c & 0xFF), float(c >> 8 & 0xFF), float(c >> 16 & 0xFF), float(c >> 24)) / 255.0f;
    };
    for (size_t i = 0; i < m.vertices.size(); ++i) {
        const auto& v = m.vertices[i];
        const glm::vec4 vals[] = {{v.position[0], v.position[1], v.position[2], 0}, {v.normal[0], v.normal[1], v.normal[2], 0},
                                  {v.tangent[0], v.tangent[1], v.tangent[2], 0},    {v.binormal[0], v.binormal[1], v.binormal[2], 0},
                                  {v.uv[0], v.uv[1], 0, 0},                         {v.uv1[0], v.uv1[1], 0, 0},
                                  bytes(v.color),                                   bytes(v.color0)};
        for (size_t a = 0; a < out.size(); ++a) {
            out[a].min = i ? glm::min(out[a].min, vals[a]) : vals[a];
            out[a].max = i ? glm::max(out[a].max, vals[a]) : vals[a];
            out[a].present = out[a].present || vals[a] != glm::vec4(0);
        }
    }
    return out;
}

void GeometryIssues::add(const GeometryIssues& o) {
    degenerate += o.degenerate, nonFinite += o.nonFinite, unused += o.unused, badIndices += o.badIndices;
    badNormals += o.badNormals, partialTriangle += o.partialTriangle, badSubmeshes += o.badSubmeshes;
    for (const auto& e : o.examples)
        if (examples.size() < 20) examples.push_back(e);
}

GeometryIssues validateGeometry(const scene::MeshData& m, float areaEpsilon) {
    GeometryIssues g;
    const auto note = [&](std::string s) {
        if (g.examples.size() < 20) g.examples.push_back(std::move(s));
    };
    const size_t n = m.vertices.size();
    std::vector<bool> used(n, false);
    const auto pos = [&](uint32_t i) { return glm::vec3(m.vertices[i].position[0], m.vertices[i].position[1], m.vertices[i].position[2]); };
    if (m.indices.size() % 3) g.partialTriangle = 1, note("index count " + std::to_string(m.indices.size()) + " is not a multiple of 3");
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        const uint32_t a = m.indices[t], b = m.indices[t + 1], c = m.indices[t + 2];
        if (a >= n || b >= n || c >= n) {
            ++g.badIndices;
            note("triangle " + std::to_string(t / 3) + ": index beyond " + std::to_string(n) + " vertices");
            continue;
        }
        used[a] = used[b] = used[c] = true;
        if (a == b || b == c || a == c || glm::length(glm::cross(pos(b) - pos(a), pos(c) - pos(a))) <= areaEpsilon) {
            if (!g.degenerate) note("triangle " + std::to_string(t / 3) + " is degenerate (" + std::to_string(a) + ", " +
                                    std::to_string(b) + ", " + std::to_string(c) + ")");
            ++g.degenerate;
        }
    }
    for (size_t i = 0; i < n; ++i) {
        const auto& v = m.vertices[i];
        bool finite = true;
        for (const float f : {v.position[0], v.position[1], v.position[2], v.normal[0], v.normal[1], v.normal[2], v.uv[0], v.uv[1]})
            finite = finite && std::isfinite(f);
        if (!finite) {
            if (!g.nonFinite) note("vertex " + std::to_string(i) + " has a NaN / infinite value");
            ++g.nonFinite;
        } else if (const float l = glm::length(glm::vec3(v.normal[0], v.normal[1], v.normal[2])); std::abs(l - 1) > 0.01f) {
            if (!g.badNormals) note("vertex " + std::to_string(i) + " normal length " + std::to_string(l));
            ++g.badNormals;
        }
        if (!used[i]) {
            if (!g.unused) note("vertex " + std::to_string(i) + " is not used by a triangle");
            ++g.unused;
        }
    }
    for (size_t s = 0; s < m.submeshes.size(); ++s)
        if (uint64_t(m.submeshes[s].firstIndex) + m.submeshes[s].indexCount > m.indices.size())
            ++g.badSubmeshes, note("submesh " + std::to_string(s) + " indexes past the index buffer");
    return g;
}

std::vector<glm::vec3> bindPositions(const scene::Skeleton& s) {
    std::vector<glm::vec3> p(s.bones.size(), glm::vec3(0));
    for (size_t i = 0; i < s.bones.size(); ++i) {
        const auto& b = s.bones[i];
        p[i] = glm::vec3(b.pivot[0], b.pivot[1], b.pivot[2]);
        if (b.parent >= 0 && size_t(b.parent) < i) p[i] += p[size_t(b.parent)];
    }
    return p;
}

BoneTree boneTree(const scene::Skeleton& s) {
    BoneTree t;
    t.children.resize(s.bones.size());
    for (uint32_t i = 0; i < s.bones.size(); ++i) {
        const int32_t p = s.bones[i].parent;
        (p >= 0 && size_t(p) < s.bones.size() && uint32_t(p) != i ? t.children[size_t(p)] : t.roots).push_back(i);
    }
    return t;
}

} // namespace ou::edit
