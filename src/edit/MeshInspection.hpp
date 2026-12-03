// Mesh and skeleton facts for the Asset Inspector (no UI): statistics, vertex attribute ranges, geometry validation,
// bind-pose bone positions. Input: decoded scene data (formats::loadDrmScene).
#pragma once

#include "scene/Assets.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ou::edit {

struct MeshStats {
    size_t vertices = 0, indices = 0, triangles = 0, submeshes = 0;
    glm::vec3 min{0}, max{0}; // mesh space (transform not applied); equal when empty
    bool skinned = false;
    int32_t skeleton = -1;
    size_t influencedBones = 0; // distinct bones the skin uses
    float lodNear = 0, lodFar = 0;
};
MeshStats meshStats(const scene::MeshData& m);

// Range of one vertex attribute over a mesh. `present`: some vertex has a non-zero value (absent inputs decode as 0).
struct AttributeRange {
    const char* name;
    int components = 0;
    glm::vec4 min{0}, max{0};
    bool present = false;
};
std::vector<AttributeRange> attributeRanges(const scene::MeshData& m); // position, normal, tangent, binormal, uv, uv1,
                                                                        // color, color0 (bytes / 255)

// Problems a renderer or a physics build trips on. Counts; `examples` holds the first few, as text.
struct GeometryIssues {
    size_t degenerate = 0;    // triangles with a repeated index or (near) zero area
    size_t nonFinite = 0;     // vertices with a NaN / infinite position, normal or uv
    size_t unused = 0;        // vertices no triangle indexes
    size_t badIndices = 0;    // indices >= vertex count (triangles with them are skipped)
    size_t badNormals = 0;    // normals whose length is not 1 within 1 % (zero normals included)
    size_t partialTriangle = 0; // index count not a multiple of 3 (1 = the tail is ignored)
    size_t badSubmeshes = 0;  // submesh index ranges outside the index buffer
    std::vector<std::string> examples;
    size_t total() const { return degenerate + nonFinite + unused + badIndices + badNormals + partialTriangle + badSubmeshes; }
    void add(const GeometryIssues& o);
};
// `areaEpsilon`: twice the triangle area below which it counts as degenerate (mesh units²).
GeometryIssues validateGeometry(const scene::MeshData& m, float areaEpsilon = 1e-6f);

// Bind-pose model-space position of every bone (the pivots summed up the chain; parents come first).
std::vector<glm::vec3> bindPositions(const scene::Skeleton& s);
// Children of each bone (index lists) and the roots (parent -1 or out of range).
struct BoneTree {
    std::vector<std::vector<uint32_t>> children;
    std::vector<uint32_t> roots;
};
BoneTree boneTree(const scene::Skeleton& s);

} // namespace ou::edit
