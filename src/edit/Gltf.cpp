// Model and image exchange (Gltf.hpp).
#include "edit/Gltf.hpp"

#include "edit/AnimImport.hpp"

#include "formats/Formats.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <nlohmann/json.hpp>
#include <stb_image.h>
#include <stb_image_write.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <map>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace ou::edit {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error(what); }

std::vector<uint8_t> readBytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) fail(p.string() + ": cannot read");
    return {std::istreambuf_iterator<char>(f), {}};
}

void writeBytes(const fs::path& p, const void* data, size_t size) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(static_cast<const char*>(data), std::streamsize(size));
    if (!f) fail(p.string() + ": cannot write");
}

std::vector<uint8_t> base64(std::string_view s) {
    static const std::string_view abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<uint8_t> out;
    uint32_t acc = 0;
    int bits = 0;
    for (const char c : s) {
        if (c == '=') break;
        const size_t v = abc.find(c);
        if (v == std::string_view::npos) {
            if (c == '\n' || c == '\r' || c == ' ') continue;
            fail("bad base64 data URI");
        }
        acc = acc << 6 | uint32_t(v), bits += 6;
        if (bits >= 8) bits -= 8, out.push_back(uint8_t(acc >> bits));
    }
    return out;
}

std::string percentDecode(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] == '%' && i + 2 < s.size()) out += char(std::stoi(std::string(s.substr(i + 1, 2)), nullptr, 16)), i += 2;
        else out += s[i];
    return out;
}

// The frame matrix of ImportFrame: file -> game.
glm::mat4 frameMatrix(const ImportFrame& f) {
    glm::mat4 m(f.scale);
    m[3][3] = 1;
    if (f.yUp) m[1] = glm::vec4(0, 0, f.scale, 0), m[2] = glm::vec4(0, -f.scale, 0, 0); // y -> z, z -> -y
    return m;
}

void computeNormals(formats::ProjectMesh& pm, size_t firstVertex, size_t firstIndex) {
    auto& m = pm.mesh;
    for (size_t v = firstVertex; v < m.vertices.size(); ++v) std::fill_n(m.vertices[v].normal, 3, 0.f);
    for (size_t i = firstIndex; i + 2 < m.indices.size(); i += 3) {
        const auto P = [&](size_t k) { return glm::make_vec3(m.vertices[m.indices[i + k]].position); };
        const glm::vec3 n = glm::cross(P(1) - P(0), P(2) - P(0)); // area weighted
        for (size_t k = 0; k < 3; ++k)
            for (int c = 0; c < 3; ++c) m.vertices[m.indices[i + k]].normal[c] += n[c];
    }
    for (size_t v = firstVertex; v < m.vertices.size(); ++v) {
        glm::vec3 n = glm::make_vec3(m.vertices[v].normal);
        n = glm::length(n) > 0 ? glm::normalize(n) : glm::vec3(0, 0, 1);
        std::copy_n(&n[0], 3, m.vertices[v].normal);
    }
}

scene::TextureData solid(glm::vec4 c) {
    scene::TextureData t;
    t.mips.push_back({1, 1, {}});
    for (int k = 0; k < 4; ++k) t.mips[0].data.push_back(uint8_t(std::lround(std::clamp(c[k], 0.f, 1.f) * 255)));
    return t;
}

void tint(scene::TextureData& t, glm::vec4 c) {
    if (c == glm::vec4(1)) return;
    auto& d = t.mips[0].data;
    for (size_t i = 0; i < d.size(); ++i) d[i] = uint8_t(std::lround(d[i] * std::clamp(c[int(i % 4)], 0.f, 1.f)));
}

} // namespace

// ---- images ---------------------------------------------------------------------------------------------------------

std::optional<scene::TextureData> loadImage(std::span<const uint8_t> bytes, std::string* why) {
    int w = 0, h = 0, n = 0;
    uint8_t* p = stbi_load_from_memory(bytes.data(), int(bytes.size()), &w, &h, &n, 4);
    if (!p) {
        if (why) *why = stbi_failure_reason() ? stbi_failure_reason() : "not a PNG or JPEG image";
        return std::nullopt;
    }
    scene::TextureData t;
    t.mips.push_back({uint32_t(w), uint32_t(h), std::vector<uint8_t>(p, p + size_t(w) * size_t(h) * 4)});
    stbi_image_free(p);
    return t;
}

std::optional<scene::TextureData> loadImage(const fs::path& path, std::string* why) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        if (why) *why = "cannot read " + path.string();
        return std::nullopt;
    }
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(f), {}};
    auto t = loadImage(bytes, why);
    if (t) t->origin = path.string();
    return t;
}

bool writePng(const fs::path& path, uint32_t width, uint32_t height, std::span<const uint8_t> rgba) {
    if (rgba.size() != size_t(width) * height * 4) return false;
    return stbi_write_png(path.c_str(), int(width), int(height), 4, rgba.data(), int(width * 4)) != 0;
}

std::vector<uint8_t> textureRgba(const scene::TextureData& t, size_t mip) {
    if (mip >= t.mips.size()) return {};
    const auto& m = t.mips[mip];
    const auto bytes = t.cube ? std::span<const uint8_t>(m.data).first(m.data.size() / 6) : std::span<const uint8_t>(m.data);
    return formats::toRgba8(t.format, m.width, m.height, bytes);
}

// ---- export ---------------------------------------------------------------------------------------------------------

ExportResult exportGltf(const scene::SceneData& sc, const fs::path& dir, const std::string& name) {
    ExportResult r;
    std::vector<uint8_t> bin;
    json j = {{"asset", {{"version", "2.0"}, {"generator", "OpenUnderworld Editor"}}},
              {"buffers", json::array()}, {"bufferViews", json::array()}, {"accessors", json::array()}, {"meshes", json::array()},
              {"nodes", json::array()}, {"materials", json::array()}};
    const auto view = [&](const void* data, size_t size, int target, size_t stride = 0) {
        while (bin.size() % 4) bin.push_back(0);
        json v = {{"buffer", 0}, {"byteOffset", bin.size()}, {"byteLength", size}};
        if (target) v["target"] = target;
        if (stride) v["byteStride"] = stride;
        bin.insert(bin.end(), static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
        j["bufferViews"].push_back(v);
        return j["bufferViews"].size() - 1;
    };
    const auto accessor = [&](size_t v, int component, size_t count, const char* type, bool normalized = false, size_t offset = 0) {
        json a = {{"bufferView", v}, {"componentType", component}, {"count", count}, {"type", type}};
        if (normalized) a["normalized"] = true;
        if (offset) a["byteOffset"] = offset;
        j["accessors"].push_back(a);
        return j["accessors"].size() - 1;
    };
    // materials by (texture, blend, alpha ref, two-sided); images by texture id
    std::map<uint32_t, int> images; // -1: not exported
    const auto image = [&](uint32_t id) {
        if (const auto it = images.find(id); it != images.end()) return it->second;
        const auto t = std::ranges::find(sc.textures, id, &scene::TextureData::id);
        int index = -1;
        if (t == sc.textures.end()) r.warnings.push_back("texture " + std::to_string(id) + " is not decoded: material left untextured");
        else {
            const auto px = textureRgba(*t);
            const std::string file = name + "_" + std::to_string(id) + ".png";
            if (px.empty() || !writePng(dir / file, t->mips[0].width, t->mips[0].height, px)) fail((dir / file).string() + ": cannot write");
            r.files.push_back(dir / file), ++r.textures;
            if (t->cube) r.warnings.push_back("texture " + std::to_string(id) + " is a cube map: face +X exported");
            j["images"].push_back({{"uri", file}});
            j["textures"].push_back({{"source", j["images"].size() - 1}});
            index = int(j["textures"].size() - 1);
        }
        images[id] = index;
        return index;
    };
    std::map<std::tuple<uint32_t, int, int, bool>, size_t> materials;
    const auto material = [&](const scene::SubMesh& s) {
        const auto key = std::tuple(s.textureId, int(s.blend), int(s.alphaRef), s.doubleSided);
        if (const auto it = materials.find(key); it != materials.end()) return it->second;
        json m = {{"pbrMetallicRoughness", {{"metallicFactor", 0.0}, {"roughnessFactor", 1.0}}}};
        m["name"] = s.textureId ? "texture " + std::to_string(s.textureId) : "untextured";
        if (s.textureId)
            if (const int t = image(s.textureId); t >= 0) m["pbrMetallicRoughness"]["baseColorTexture"] = {{"index", t}};
        if (s.alphaRef) m["alphaMode"] = "MASK", m["alphaCutoff"] = s.alphaRef / 255.0;
        else if (s.blend != scene::Blend::Opaque) m["alphaMode"] = "BLEND";
        if (s.doubleSided) m["doubleSided"] = true;
        j["materials"].push_back(m);
        return materials[key] = j["materials"].size() - 1;
    };
    // skeletons: joint nodes at the bind pose (pivots), inverse bind matrices
    std::vector<size_t> skins(sc.skeletons.size(), SIZE_MAX);
    json rootChildren = json::array();
    for (size_t k = 0; k < sc.skeletons.size(); ++k) {
        const auto& sk = sc.skeletons[k];
        if (sk.bones.empty()) continue;
        const size_t first = j["nodes"].size();
        std::vector<glm::vec3> bind(sk.bones.size());
        std::vector<float> ibm;
        for (size_t b = 0; b < sk.bones.size(); ++b) {
            const auto& bone = sk.bones[b];
            const glm::vec3 pivot = glm::make_vec3(bone.pivot);
            bind[b] = (bone.parent >= 0 && size_t(bone.parent) < b ? bind[size_t(bone.parent)] : glm::vec3(0)) + pivot;
            j["nodes"].push_back({{"name", "bone " + std::to_string(b)}, {"translation", {pivot.x, pivot.y, pivot.z}}});
            const glm::mat4 inv = glm::translate(glm::mat4(1), -bind[b]);
            ibm.insert(ibm.end(), glm::value_ptr(inv), glm::value_ptr(inv) + 16);
        }
        json joints = json::array();
        for (size_t b = 0; b < sk.bones.size(); ++b) {
            joints.push_back(first + b);
            const int32_t p = sk.bones[b].parent;
            if (p >= 0 && size_t(p) < b) j["nodes"][first + size_t(p)]["children"].push_back(first + b);
            else rootChildren.push_back(first + b);
        }
        const size_t inverse = accessor(view(ibm.data(), ibm.size() * 4, 0), 5126, sk.bones.size(), "MAT4");
        j["skins"].push_back({{"joints", joints}, {"inverseBindMatrices", inverse}, {"skeleton", first}, {"name", sk.origin}});
        skins[k] = j["skins"].size() - 1;
        r.joints += sk.bones.size();
    }
    for (const auto& m : sc.meshes) {
        if (m.vertices.empty() || m.indices.empty()) continue;
        const size_t n = m.vertices.size();
        std::vector<float> pos(n * 3), nrm(n * 3), uv(n * 2), uv1(n * 2);
        std::vector<uint8_t> col(n * 4);
        bool hasUv1 = false, hasColour = false;
        glm::vec3 lo(INFINITY), hi(-INFINITY);
        for (size_t i = 0; i < n; ++i) {
            const auto& v = m.vertices[i];
            const glm::vec3 p = glm::make_vec3(v.position);
            lo = glm::min(lo, p), hi = glm::max(hi, p);
            std::copy_n(v.position, 3, &pos[i * 3]);
            glm::vec3 nn = glm::make_vec3(v.normal);
            nn = glm::length(nn) > 1e-6f && std::isfinite(nn.x + nn.y + nn.z) ? glm::normalize(nn) : glm::vec3(0, 0, 1);
            std::copy_n(&nn[0], 3, &nrm[i * 3]);
            std::copy_n(v.uv, 2, &uv[i * 2]), std::copy_n(v.uv1, 2, &uv1[i * 2]);
            hasUv1 |= v.uv1[0] != 0 || v.uv1[1] != 0, hasColour |= v.color != 0xFFFFFFFF;
            std::memcpy(&col[i * 4], &v.color, 4);
        }
        if (!std::isfinite(lo.x + lo.y + lo.z + hi.x + hi.y + hi.z)) {
            r.warnings.push_back(m.origin + ": non-finite positions, mesh left out");
            continue;
        }
        json attrs = {{"POSITION", accessor(view(pos.data(), pos.size() * 4, 34962), 5126, n, "VEC3")},
                      {"NORMAL", accessor(view(nrm.data(), nrm.size() * 4, 34962), 5126, n, "VEC3")},
                      {"TEXCOORD_0", accessor(view(uv.data(), uv.size() * 4, 34962), 5126, n, "VEC2")}};
        j["accessors"][attrs["POSITION"].get<size_t>()]["min"] = {lo.x, lo.y, lo.z};
        j["accessors"][attrs["POSITION"].get<size_t>()]["max"] = {hi.x, hi.y, hi.z};
        if (hasUv1) attrs["TEXCOORD_1"] = accessor(view(uv1.data(), uv1.size() * 4, 34962), 5126, n, "VEC2");
        if (hasColour) attrs["COLOR_0"] = accessor(view(col.data(), col.size(), 34962), 5121, n, "VEC4", true);
        const bool skinned = m.skeleton >= 0 && size_t(m.skeleton) < skins.size() && skins[size_t(m.skeleton)] != SIZE_MAX && m.skin.size() == n;
        if (skinned) {
            const size_t bones = sc.skeletons[size_t(m.skeleton)].bones.size();
            std::vector<uint16_t> jnt(n * 4);
            std::vector<uint8_t> wgt(n * 4);
            for (size_t i = 0; i < n; ++i) {
                const auto& s = m.skin[i];
                int sum = 0;
                for (int k = 0; k < 4; ++k) {
                    const bool ok = s.bone[k] < bones;
                    jnt[i * 4 + size_t(k)] = ok ? s.bone[k] : 0, wgt[i * 4 + size_t(k)] = ok ? s.weight[k] : 0, sum += wgt[i * 4 + size_t(k)];
                }
                if (sum != 255) { // glTF: weights sum to one; the largest takes the rounding
                    const auto big = std::max_element(&wgt[i * 4], &wgt[i * 4 + 4]);
                    *big = uint8_t(std::clamp(int(*big) + 255 - sum, 0, 255));
                }
            }
            attrs["JOINTS_0"] = accessor(view(jnt.data(), jnt.size() * 2, 34962), 5123, n, "VEC4");
            attrs["WEIGHTS_0"] = accessor(view(wgt.data(), wgt.size(), 34962), 5121, n, "VEC4", true);
        }
        const size_t indexView = view(m.indices.data(), m.indices.size() * 4, 34963);
        json prims = json::array();
        std::vector<scene::SubMesh> subs = m.submeshes;
        if (subs.empty()) subs.push_back({.firstIndex = 0, .indexCount = uint32_t(m.indices.size())});
        for (const auto& s : subs) {
            if (!s.indexCount || uint64_t(s.firstIndex) + s.indexCount > m.indices.size()) continue;
            prims.push_back({{"attributes", attrs}, {"indices", accessor(indexView, 5125, s.indexCount, "SCALAR", false, size_t(s.firstIndex) * 4)},
                             {"material", material(s)}});
            r.triangles += s.indexCount / 3;
        }
        if (prims.empty()) continue;
        j["meshes"].push_back({{"name", m.origin}, {"primitives", prims}});
        json node = {{"name", m.origin}, {"mesh", j["meshes"].size() - 1}};
        if (skinned) node["skin"] = skins[size_t(m.skeleton)];
        else if (!std::equal(m.transform, m.transform + 16, glm::value_ptr(glm::mat4(1)))) node["matrix"] = std::vector<float>(m.transform, m.transform + 16);
        j["nodes"].push_back(node);
        rootChildren.push_back(j["nodes"].size() - 1);
        ++r.meshes;
    }
    if (!r.meshes) fail("nothing to export: no mesh with geometry");
    // root: Z-up game units -> Y-up metres
    const float s = 1.0f / kGameUnitsPerMetre;
    j["nodes"].push_back({{"name", name}, {"children", rootChildren}, {"matrix", {s, 0, 0, 0, 0, 0, -s, 0, 0, s, 0, 0, 0, 0, 0, 1}}});
    j["scenes"] = json::array({{{"nodes", {j["nodes"].size() - 1}}}});
    j["scene"] = 0;
    j["buffers"].push_back({{"uri", name + ".bin"}, {"byteLength", bin.size()}});
    const std::string text = j.dump(1);
    writeBytes(dir / (name + ".gltf"), text.data(), text.size());
    writeBytes(dir / (name + ".bin"), bin.data(), bin.size());
    r.files.insert(r.files.begin(), {dir / (name + ".gltf"), dir / (name + ".bin")});
    return r;
}

// ---- glTF import ----------------------------------------------------------------------------------------------------

namespace {

struct Gltf {
    json j;
    fs::path dir;
    std::vector<std::vector<uint8_t>> buffers;
    ImportedModel* out = nullptr;

    std::vector<uint8_t> uri(const std::string& u) {
        if (u.starts_with("data:")) {
            const size_t comma = u.find(',');
            if (comma == std::string::npos || u.substr(0, comma).find(";base64") == std::string::npos) fail("data URI without base64");
            return base64(std::string_view(u).substr(comma + 1));
        }
        if (u.find("://") != std::string::npos) fail("URI " + u + ": only files next to the model and data URIs are read");
        const fs::path p = dir / percentDecode(u);
        out->files.push_back(p);
        return readBytes(p);
    }
    std::span<const uint8_t> viewBytes(size_t v, size_t* stride = nullptr) {
        const json& bv = j.at("bufferViews").at(v);
        const auto& b = buffers.at(bv.at("buffer").get<size_t>());
        const size_t off = bv.value("byteOffset", size_t(0)), len = bv.at("byteLength").get<size_t>();
        if (off + len > b.size()) fail("bufferView " + std::to_string(v) + " past its buffer");
        if (stride) *stride = bv.value("byteStride", size_t(0));
        return std::span(b).subspan(off, len);
    }
    // An accessor as floats (`comps` per element; normalized integers mapped to [0, 1] / [-1, 1]).
    std::vector<float> floats(size_t a, int comps) {
        const json& acc = j.at("accessors").at(a);
        if (acc.contains("sparse")) fail("sparse accessors are not supported");
        static const std::map<std::string, int> types = {{"SCALAR", 1}, {"VEC2", 2}, {"VEC3", 3}, {"VEC4", 4}, {"MAT4", 16}};
        const int n = types.at(acc.at("type").get<std::string>());
        if (n < comps) fail("accessor " + std::to_string(a) + " has " + std::to_string(n) + " components, needs " + std::to_string(comps));
        const size_t count = acc.at("count").get<size_t>();
        const int ct = acc.at("componentType").get<int>();
        const bool norm = acc.value("normalized", false);
        const size_t csize = ct == 5126 || ct == 5125 ? 4 : ct == 5122 || ct == 5123 ? 2 : 1;
        std::vector<float> out(count * size_t(comps), 0.f);
        if (!acc.contains("bufferView")) return out; // all zero (glTF)
        size_t stride = 0;
        const auto bytes = viewBytes(acc["bufferView"].get<size_t>(), &stride);
        if (!stride) stride = csize * size_t(n);
        const size_t off = acc.value("byteOffset", size_t(0));
        if (count && off + (count - 1) * stride + csize * size_t(n) > bytes.size()) fail("accessor " + std::to_string(a) + " past its bufferView");
        for (size_t i = 0; i < count; ++i)
            for (int c = 0; c < comps; ++c) {
                const uint8_t* p = bytes.data() + off + i * stride + size_t(c) * csize;
                float v = 0;
                switch (ct) {
                case 5126: std::memcpy(&v, p, 4); break;
                case 5125: { uint32_t x; std::memcpy(&x, p, 4); v = float(x); break; }
                case 5123: { uint16_t x; std::memcpy(&x, p, 2); v = norm ? x / 65535.f : float(x); break; }
                case 5122: { int16_t x; std::memcpy(&x, p, 2); v = norm ? std::max(x / 32767.f, -1.f) : float(x); break; }
                case 5121: v = norm ? *p / 255.f : float(*p); break;
                case 5120: { const int8_t x = int8_t(*p); v = norm ? std::max(x / 127.f, -1.f) : float(x); break; }
                default: fail("componentType " + std::to_string(ct));
                }
                out[i * size_t(comps) + size_t(c)] = v;
            }
        return out;
    }
    std::vector<uint32_t> indices(size_t a) {
        const json& acc = j.at("accessors").at(a);
        const int ct = acc.at("componentType").get<int>();
        if (ct != 5121 && ct != 5123 && ct != 5125) fail("indices must be unsigned integers");
        const auto f = floats(a, 1);
        std::vector<uint32_t> out(f.size());
        for (size_t i = 0; i < f.size(); ++i) out[i] = uint32_t(f[i]);
        if (ct == 5125) { // exact for every uint32 (floats lose precision past 2^24)
            const json& acc2 = j["accessors"][a];
            size_t stride = 0;
            const auto bytes = viewBytes(acc2["bufferView"].get<size_t>(), &stride);
            const size_t off = acc2.value("byteOffset", size_t(0));
            for (size_t i = 0; i < out.size(); ++i) std::memcpy(&out[i], bytes.data() + off + i * (stride ? stride : 4), 4);
        }
        return out;
    }
};

glm::mat4 nodeMatrix(const json& n) {
    if (n.contains("matrix")) {
        std::array<float, 16> m{};
        for (size_t i = 0; i < 16; ++i) m[i] = n["matrix"].at(i).get<float>();
        return glm::make_mat4(m.data());
    }
    glm::mat4 m(1);
    if (n.contains("translation")) m = glm::translate(m, {n["translation"][0].get<float>(), n["translation"][1].get<float>(), n["translation"][2].get<float>()});
    if (n.contains("rotation"))
        m *= glm::mat4_cast(glm::quat(n["rotation"][3].get<float>(), n["rotation"][0].get<float>(), n["rotation"][1].get<float>(), n["rotation"][2].get<float>()));
    if (n.contains("scale")) m = glm::scale(m, {n["scale"][0].get<float>(), n["scale"][1].get<float>(), n["scale"][2].get<float>()});
    return m;
}

void loadGltfFile(Gltf& g, const fs::path& path) {
    const auto bytes = readBytes(path);
    std::vector<uint8_t> glbBin;
    bool glb = false;
    {
        if (bytes.size() >= 12 && std::memcmp(bytes.data(), "glTF", 4) == 0) {
            glb = true;
            uint32_t version, length;
            std::memcpy(&version, &bytes[4], 4), std::memcpy(&length, &bytes[8], 4);
            if (version != 2) fail("GLB version " + std::to_string(version));
            size_t at = 12;
            while (at + 8 <= std::min<size_t>(length, bytes.size())) {
                uint32_t len, type;
                std::memcpy(&len, &bytes[at], 4), std::memcpy(&type, &bytes[at + 4], 4);
                if (at + 8 + len > bytes.size()) fail("GLB chunk past the end");
                const auto* p = &bytes[at + 8];
                if (type == 0x4E4F534A) g.j = json::parse(p, p + len);
                else if (type == 0x004E4942) glbBin.assign(p, p + len);
                at += 8 + len;
            }
            if (g.j.is_null()) fail("GLB without a JSON chunk");
        } else {
            g.j = json::parse(bytes.begin(), bytes.end());
        }
        const std::string version = g.j.at("asset").at("version").get<std::string>();
        if (!version.starts_with("2.")) fail("glTF version " + version + " (2.x is read)");
        for (const auto& b : g.j.value("buffers", json::array())) {
            if (!b.contains("uri")) {
                if (!glb) fail("a buffer without uri outside a GLB");
                g.buffers.push_back(glbBin);
            } else {
                g.buffers.push_back(g.uri(b["uri"].get<std::string>()));
            }
        }
    }
}

} // namespace

ImportedModel importGltf(const fs::path& path, const ImportFrame& frame) {
    ImportedModel out;
    out.files.push_back(path);
    Gltf g;
    g.dir = path.parent_path(), g.out = &out;
    try {
        loadGltfFile(g, path);
        // materials -> texture index in out.model.textures (ids 1..n), cached by material
        std::map<int, uint32_t> matTexture;
        std::map<std::string, uint32_t> made; // texture key -> id
        const auto textureOf = [&](int mi, scene::SubMesh& s, int& texCoord) -> uint32_t {
            texCoord = 0;
            if (mi < 0) return 0;
            const json& m = g.j.at("materials").at(size_t(mi));
            const std::string mode = m.value("alphaMode", "OPAQUE");
            if (mode == "BLEND") s.blend = scene::Blend::Alpha;
            else if (mode == "MASK") s.alphaRef = uint8_t(std::lround(std::clamp(m.value("alphaCutoff", 0.5), 0.0, 1.0) * 255));
            s.doubleSided = m.value("doubleSided", false);
            glm::vec4 factor(1);
            const json pbr = m.value("pbrMetallicRoughness", json::object());
            if (pbr.contains("baseColorFactor"))
                for (int k = 0; k < 4; ++k) factor[k] = pbr["baseColorFactor"][size_t(k)].get<float>();
            int image = -1;
            if (pbr.contains("baseColorTexture")) {
                texCoord = pbr["baseColorTexture"].value("texCoord", 0);
                const json& t = g.j.at("textures").at(pbr["baseColorTexture"].at("index").get<size_t>());
                if (t.contains("source")) image = t["source"].get<int>();
                else out.warnings.push_back("material " + std::to_string(mi) + ": texture without a PNG / JPEG source (extensions are not read)");
            }
            const std::string key = std::to_string(image) + ":" + std::to_string(factor.x) + "," + std::to_string(factor.y) + "," +
                                    std::to_string(factor.z) + "," + std::to_string(factor.w);
            if (const auto it = made.find(key); it != made.end()) return it->second;
            std::optional<scene::TextureData> tex;
            if (image >= 0) {
                const json& im = g.j.at("images").at(size_t(image));
                std::string why;
                if (im.contains("uri")) {
                    const std::string u = im["uri"].get<std::string>();
                    const auto data = g.uri(u);
                    tex = loadImage(data, &why);
                } else {
                    tex = loadImage(g.viewBytes(im.at("bufferView").get<size_t>()), &why);
                }
                if (!tex) out.warnings.push_back("image " + std::to_string(image) + ": " + why + " (base colour used)");
                else tint(*tex, factor);
            }
            if (!tex) {
                if (factor == glm::vec4(1) && image < 0) return made[key] = 0; // plain white: untextured
                tex = solid(factor);
            }
            tex->id = uint32_t(out.model.textures.size() + 1);
            out.model.textures.push_back(std::move(*tex));
            return made[key] = out.model.textures.back().id;
        };
        auto& mesh = out.model.mesh;
        const glm::mat4 F = frameMatrix(frame);
        size_t skinned = 0;
        const std::function<void(size_t, const glm::mat4&, int)> visit = [&](size_t ni, const glm::mat4& parent, int depth) {
            if (depth > 64) fail("node hierarchy deeper than 64 (a cycle?)");
            const json& n = g.j.at("nodes").at(ni);
            const glm::mat4 world = parent * nodeMatrix(n);
            if (n.contains("mesh")) {
                skinned += n.contains("skin");
                const glm::mat4 M = F * world;
                const glm::mat3 N = glm::transpose(glm::inverse(glm::mat3(M)));
                const bool flip = glm::determinant(glm::mat3(M)) < 0;
                for (const auto& p : g.j.at("meshes").at(n["mesh"].get<size_t>()).at("primitives")) {
                    if (p.value("mode", 4) != 4) {
                        out.warnings.push_back("node " + std::to_string(ni) + ": a primitive of mode " + std::to_string(p.value("mode", 4)) + " left out (triangles only)");
                        continue;
                    }
                    const json& at = p.at("attributes");
                    if (!at.contains("POSITION")) fail("primitive without POSITION");
                    scene::SubMesh s;
                    int texCoord = 0;
                    s.textureId = textureOf(p.value("material", -1), s, texCoord);
                    const auto P = g.floats(at["POSITION"].get<size_t>(), 3);
                    const size_t count = P.size() / 3, base = mesh.vertices.size(), firstIndex = mesh.indices.size();
                    const std::string uvName = "TEXCOORD_" + std::to_string(texCoord);
                    const auto Nn = at.contains("NORMAL") ? g.floats(at["NORMAL"].get<size_t>(), 3) : std::vector<float>{};
                    const auto T = at.contains(uvName) ? g.floats(at[uvName].get<size_t>(), 2) : std::vector<float>(count * 2);
                    const auto T1 = at.contains("TEXCOORD_1") ? g.floats(at["TEXCOORD_1"].get<size_t>(), 2) : std::vector<float>(count * 2);
                    std::vector<float> C;
                    int ccomps = 0;
                    if (at.contains("COLOR_0")) {
                        ccomps = g.j["accessors"][at["COLOR_0"].get<size_t>()]["type"] == "VEC3" ? 3 : 4;
                        C = g.floats(at["COLOR_0"].get<size_t>(), ccomps);
                    }
                    if (T.size() != count * 2 || (!Nn.empty() && Nn.size() != count * 3)) fail("primitive attributes of different counts");
                    for (size_t i = 0; i < count; ++i) {
                        scene::Vertex v{};
                        const glm::vec3 q(M * glm::vec4(P[i * 3], P[i * 3 + 1], P[i * 3 + 2], 1));
                        std::copy_n(&q[0], 3, v.position);
                        if (!Nn.empty()) {
                            glm::vec3 nn = N * glm::vec3(Nn[i * 3], Nn[i * 3 + 1], Nn[i * 3 + 2]);
                            nn = glm::length(nn) > 0 ? glm::normalize(nn) : glm::vec3(0, 0, 1);
                            std::copy_n(&nn[0], 3, v.normal);
                        }
                        v.uv[0] = T[i * 2], v.uv[1] = frame.flipV ? 1 - T[i * 2 + 1] : T[i * 2 + 1];
                        v.uv1[0] = T1[i * 2], v.uv1[1] = T1[i * 2 + 1];
                        if (ccomps) {
                            uint32_t c = 0;
                            for (int k = 0; k < 4; ++k)
                                c |= uint32_t(std::lround(std::clamp(k < ccomps ? C[i * size_t(ccomps) + size_t(k)] : 1.f, 0.f, 1.f) * 255)) << (8 * k);
                            v.color = c;
                        }
                        mesh.vertices.push_back(v);
                    }
                    std::vector<uint32_t> idx;
                    if (p.contains("indices")) idx = g.indices(p["indices"].get<size_t>());
                    else for (uint32_t i = 0; i < count; ++i) idx.push_back(i);
                    if (idx.size() % 3) fail("a triangle primitive's index count is not a multiple of 3");
                    for (size_t i = 0; i < idx.size(); i += 3)
                        for (const size_t k : flip ? std::array<size_t, 3>{0, 2, 1} : std::array<size_t, 3>{0, 1, 2}) {
                            if (idx[i + k] >= count) fail("index " + std::to_string(idx[i + k]) + " past the primitive's vertices");
                            mesh.indices.push_back(uint32_t(base + idx[i + k]));
                        }
                    if (Nn.empty()) computeNormals(out.model, base, firstIndex); // this primitive's only
                    s.firstIndex = uint32_t(firstIndex), s.indexCount = uint32_t(mesh.indices.size() - firstIndex);
                    if (s.indexCount) mesh.submeshes.push_back(s);
                }
            }
            for (const auto& c : n.value("children", json::array())) visit(c.get<size_t>(), world, depth + 1);
        };
        std::vector<size_t> roots;
        if (g.j.contains("scenes") && !g.j["scenes"].empty()) {
            for (const auto& r : g.j["scenes"].at(g.j.value("scene", size_t(0))).value("nodes", json::array())) roots.push_back(r.get<size_t>());
        } else {
            std::set<size_t> children;
            for (const auto& n : g.j.value("nodes", json::array()))
                for (const auto& c : n.value("children", json::array())) children.insert(c.get<size_t>());
            for (size_t i = 0; i < g.j.value("nodes", json::array()).size(); ++i)
                if (!children.contains(i)) roots.push_back(i);
        }
        for (const size_t r : roots) visit(r, glm::mat4(1), 0);
        if (skinned) out.warnings.push_back(std::to_string(skinned) + " skinned mesh node(s) imported in their bind pose (static)");
    } catch (const json::exception& e) {
        fail(path.string() + ": " + e.what());
    } catch (const std::runtime_error& e) {
        const std::string w = e.what();
        if (w.starts_with(path.string())) throw;
        fail(path.string() + ": " + w);
    }
    if (out.model.mesh.indices.empty()) fail(path.string() + ": no triangles");
    out.model.mesh.origin = path.string();
    return out;
}

// ---- OBJ import -----------------------------------------------------------------------------------------------------

// ---- glTF animations ------------------------------------------------------------------------------------------------

AnimSource readGltfAnimations(const fs::path& path, size_t skinIndex) {
    AnimSource out;
    out.file = path, out.format = "glTF";
    ImportedModel unused;
    Gltf g;
    g.dir = path.parent_path(), g.out = &unused;
    try {
        loadGltfFile(g, path);
        const json skins = g.j.value("skins", json::array());
        if (skinIndex >= skins.size()) fail("the file has " + std::to_string(skins.size()) + " skin(s), no skin " + std::to_string(skinIndex));
        const json& nodes = g.j.at("nodes");
        std::vector<int> parentNode(nodes.size(), -1);
        for (size_t i = 0; i < nodes.size(); ++i)
            for (const auto& c : nodes[i].value("children", json::array())) parentNode.at(c.get<size_t>()) = int(i);
        const json& jn = skins[skinIndex].at("joints");
        std::map<size_t, int> jointOf;
        for (size_t k = 0; k < jn.size(); ++k) jointOf[jn[k].get<size_t>()] = int(k);
        if (jointOf.empty()) fail("the skin has no joints");
        for (size_t k = 0; k < jn.size(); ++k) {
            const size_t ni = jn[k].get<size_t>();
            const json& n = nodes.at(ni);
            SourceJoint sj;
            sj.name = n.value("name", "joint " + std::to_string(k));
            const glm::mat4 m = nodeMatrix(n);
            sj.restPos = glm::vec3(m[3]);
            if (n.contains("rotation") && !n.contains("matrix"))
                sj.restRot = glm::quat(n["rotation"][3].get<float>(), n["rotation"][0].get<float>(), n["rotation"][1].get<float>(), n["rotation"][2].get<float>());
            else {
                glm::mat3 r(m);
                for (int c = 0; c < 3; ++c) r[c] = glm::length(r[c]) > 1e-12f ? glm::normalize(r[c]) : r[c];
                sj.restRot = glm::quat_cast(r);
            }
            int p = parentNode.at(ni);
            glm::mat4 outer(1);
            while (p >= 0 && !jointOf.contains(size_t(p))) outer = nodeMatrix(nodes[size_t(p)]) * outer, p = parentNode[size_t(p)];
            if (p >= 0) sj.parent = jointOf[size_t(p)];
            else sj.outer = outer;
            if (p >= 0 && outer != glm::mat4(1)) out.warnings.push_back("joint '" + sj.name + "': non-joint nodes between it and its parent joint are ignored");
            out.joints.push_back(std::move(sj));
        }
        size_t droppedScale = 0, droppedNodes = 0;
        for (const auto& a : g.j.value("animations", json::array())) {
            SourceClip c;
            c.name = a.value("name", "animation " + std::to_string(out.clips.size()));
            c.tracks.assign(out.joints.size(), {});
            for (const auto& ch : a.at("channels")) {
                const json& target = ch.at("target");
                if (!target.contains("node")) continue;
                const auto jt = jointOf.find(target["node"].get<size_t>());
                const std::string pathName = target.at("path").get<std::string>();
                if (jt == jointOf.end()) {
                    ++droppedNodes;
                    continue;
                }
                const json& smp = a.at("samplers").at(ch.at("sampler").get<size_t>());
                const std::string interp = smp.value("interpolation", "LINEAR");
                const auto times = g.floats(smp.at("input").get<size_t>(), 1);
                const int comps = pathName == "rotation" ? 4 : 3;
                if (pathName != "rotation" && pathName != "translation") {
                    droppedScale += pathName == "scale";
                    continue;
                }
                auto vals = g.floats(smp.at("output").get<size_t>(), comps);
                const size_t per = interp == "CUBICSPLINE" ? 3 : 1; // in-tangent, value, out-tangent: the value is kept
                if (vals.size() < times.size() * per * size_t(comps)) fail("an animation sampler has fewer outputs than inputs");
                SourceTrack& tr = c.tracks[size_t(jt->second)];
                std::vector<float> tt(times.begin(), times.end());
                if (pathName == "translation") {
                    tr.tt = tt, tr.stepT = interp == "STEP";
                    for (size_t i = 0; i < times.size(); ++i) {
                        const float* v = &vals[(i * per + (per == 3 ? 1 : 0)) * 3];
                        tr.t.emplace_back(v[0], v[1], v[2]);
                    }
                } else {
                    tr.rt = tt, tr.stepR = interp == "STEP";
                    for (size_t i = 0; i < times.size(); ++i) {
                        const float* v = &vals[(i * per + (per == 3 ? 1 : 0)) * 4];
                        glm::quat q(v[3], v[0], v[1], v[2]);
                        tr.r.push_back(glm::length(q) > 1e-12f ? glm::normalize(q) : glm::quat(1, 0, 0, 0));
                    }
                }
                if (!times.empty()) c.duration = std::max(c.duration, times.back());
            }
            out.clips.push_back(std::move(c));
        }
        if (droppedScale) out.warnings.push_back(std::to_string(droppedScale) + " scale channel(s) ignored (the game's clips keep their scales)");
        if (droppedNodes) out.warnings.push_back(std::to_string(droppedNodes) + " channel(s) of nodes that are not joints of the skin ignored");
        if (out.clips.empty()) fail("the file has no animations");
    } catch (const json::exception& e) {
        fail(path.string() + ": " + e.what());
    } catch (const std::runtime_error& e) {
        const std::string w = e.what();
        if (w.starts_with(path.string())) throw;
        fail(path.string() + ": " + w);
    }
    return out;
}

namespace {
std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}
} // namespace

ImportedModel importObj(const fs::path& path, ImportFrame frame) {
    frame.flipV = true;
    ImportedModel out;
    out.files.push_back(path);
    std::ifstream f(path);
    if (!f) fail(path.string() + ": cannot read");
    struct Mtl { glm::vec4 kd{1}; std::string map; };
    std::map<std::string, Mtl> mtls;
    std::map<std::string, uint32_t> textureOf; // material -> texture id
    std::vector<glm::vec3> V, VN;
    std::vector<glm::vec2> VT;
    std::map<std::tuple<int, int, int>, uint32_t> seen;
    auto& mesh = out.model.mesh;
    const glm::mat4 F = frameMatrix(frame);
    const glm::mat3 N = glm::transpose(glm::inverse(glm::mat3(F)));
    std::string current;
    bool needNormals = false;
    const auto startSubmesh = [&]() {
        scene::SubMesh s;
        s.firstIndex = uint32_t(mesh.indices.size());
        if (const auto it = textureOf.find(current); it != textureOf.end()) s.textureId = it->second;
        else if (const auto m = mtls.find(current); m != mtls.end()) {
            std::optional<scene::TextureData> t;
            if (!m->second.map.empty()) {
                std::string why;
                const fs::path p = path.parent_path() / m->second.map;
                out.files.push_back(p);
                t = loadImage(p, &why);
                if (!t) out.warnings.push_back("material " + current + ": " + why + " (Kd used)");
                else tint(*t, m->second.kd);
            }
            if (!t && m->second.kd != glm::vec4(1)) t = solid(m->second.kd);
            if (t) {
                t->id = uint32_t(out.model.textures.size() + 1);
                out.model.textures.push_back(std::move(*t));
                s.textureId = out.model.textures.back().id;
            }
            textureOf[current] = s.textureId;
        }
        mesh.submeshes.push_back(s);
    };
    std::string line;
    size_t lineNo = 0;
    const auto bad = [&](const std::string& what) { fail(path.string() + ":" + std::to_string(lineNo) + ": " + what); };
    while (std::getline(f, line)) {
        ++lineNo;
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        std::istringstream s(line);
        std::string tag;
        s >> tag;
        if (tag == "v") {
            glm::vec3 p;
            if (!(s >> p.x >> p.y >> p.z)) bad("v needs x y z");
            V.push_back(glm::vec3(F * glm::vec4(p, 1)));
        } else if (tag == "vt") {
            glm::vec2 t(0);
            if (!(s >> t.x)) bad("vt needs u");
            s >> t.y;
            VT.push_back(t);
        } else if (tag == "vn") {
            glm::vec3 n;
            if (!(s >> n.x >> n.y >> n.z)) bad("vn needs x y z");
            VN.push_back(glm::length(N * n) > 0 ? glm::normalize(N * n) : glm::vec3(0, 0, 1));
        } else if (tag == "mtllib") {
            const fs::path p = path.parent_path() / trim(line.substr(6));
            std::ifstream m(p);
            if (!m) {
                out.warnings.push_back("mtllib " + p.string() + " not found: materials untextured");
                continue;
            }
            out.files.push_back(p);
            std::string ml, name;
            while (std::getline(m, ml)) {
                ml = trim(ml);
                std::istringstream ms(ml);
                std::string mt;
                ms >> mt;
                if (mt == "newmtl") name = trim(ml.substr(6)), mtls[name];
                else if (mt == "Kd" && !name.empty()) ms >> mtls[name].kd.x >> mtls[name].kd.y >> mtls[name].kd.z;
                else if ((mt == "d") && !name.empty()) ms >> mtls[name].kd.w;
                else if (mt == "map_Kd" && !name.empty()) { // the file name is the last token (options before it)
                    std::string tok, last;
                    while (ms >> tok) last = tok;
                    mtls[name].map = last;
                }
            }
        } else if (tag == "usemtl") {
            current = trim(line.substr(6));
            if (!mesh.submeshes.empty() && mesh.submeshes.back().firstIndex == mesh.indices.size()) mesh.submeshes.pop_back();
            startSubmesh();
        } else if (tag == "f") {
            if (mesh.submeshes.empty()) startSubmesh();
            std::vector<uint32_t> poly;
            std::string tok;
            while (s >> tok) {
                int idx[3] = {0, 0, 0};
                size_t at = 0;
                for (int k = 0; k < 3 && at <= tok.size(); ++k) {
                    const size_t slash = tok.find('/', at);
                    const std::string part = tok.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
                    if (!part.empty()) idx[k] = std::stoi(part);
                    if (slash == std::string::npos) break;
                    at = slash + 1;
                }
                const auto resolve = [&](int i, size_t n, const char* what) {
                    const long r = i < 0 ? long(n) + i : long(i) - 1;
                    if (r < 0 || size_t(r) >= n) bad(std::string(what) + " index " + std::to_string(i) + " out of range");
                    return int(r);
                };
                const int v = resolve(idx[0], V.size(), "vertex");
                const int t = idx[1] ? resolve(idx[1], VT.size(), "texture") : -1;
                const int n = idx[2] ? resolve(idx[2], VN.size(), "normal") : -1;
                needNormals |= n < 0;
                const auto key = std::tuple(v, t, n);
                auto it = seen.find(key);
                if (it == seen.end()) {
                    scene::Vertex vx{};
                    std::copy_n(&V[size_t(v)][0], 3, vx.position);
                    if (t >= 0) vx.uv[0] = VT[size_t(t)].x, vx.uv[1] = frame.flipV ? 1 - VT[size_t(t)].y : VT[size_t(t)].y;
                    if (n >= 0) std::copy_n(&VN[size_t(n)][0], 3, vx.normal);
                    it = seen.emplace(key, uint32_t(mesh.vertices.size())).first;
                    mesh.vertices.push_back(vx);
                }
                poly.push_back(it->second);
            }
            if (poly.size() < 3) bad("a face needs three vertices");
            for (size_t i = 1; i + 1 < poly.size(); ++i) mesh.indices.insert(mesh.indices.end(), {poly[0], poly[i], poly[i + 1]});
        }
    }
    for (auto& s : mesh.submeshes) s.indexCount = 0;
    for (size_t k = 0; k < mesh.submeshes.size(); ++k)
        mesh.submeshes[k].indexCount = uint32_t((k + 1 < mesh.submeshes.size() ? mesh.submeshes[k + 1].firstIndex : mesh.indices.size()) - mesh.submeshes[k].firstIndex);
    std::erase_if(mesh.submeshes, [](const scene::SubMesh& s) { return s.indexCount == 0; });
    if (mesh.indices.empty()) fail(path.string() + ": no faces");
    if (needNormals) { // faces without normals: area-weighted vertex normals of the whole mesh
        const auto keep = mesh.vertices;
        computeNormals(out.model, 0, 0);
        for (size_t i = 0; i < keep.size(); ++i)
            if (glm::length(glm::make_vec3(keep[i].normal)) > 0) std::copy_n(keep[i].normal, 3, mesh.vertices[i].normal);
    }
    mesh.origin = path.string();
    return out;
}

} // namespace ou::edit
