// Import / export pipeline (edit/Gltf.hpp, edit/Import.hpp): OBJ / glTF readers, glTF export round trips, the registry.
#include "edit/Gltf.hpp"
#include "edit/Import.hpp"
#include "formats/Formats.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <unistd.h>

using namespace ou;
using namespace ou::edit;
namespace fs = std::filesystem;

namespace {

fs::path scratch(const std::string& name) {
    const fs::path d = fs::temp_directory_path() / ("ou_import_" + std::to_string(::getpid())) / name;
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

// A unit cube (OBJ, Y-up metres) with one material whose map is a 2x2 PNG.
fs::path writeCube(const fs::path& dir, uint8_t red = 255) {
    const std::vector<uint8_t> px = {red, 0, 255, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    EXPECT_TRUE(writePng(dir / "cube.png", 2, 2, px));
    std::ofstream(dir / "cube.mtl") << "newmtl box\nKd 1 1 1\nmap_Kd cube.png\n";
    std::ofstream o(dir / "cube.obj");
    o << "mtllib cube.mtl\n";
    for (int i = 0; i < 8; ++i) o << "v " << (i & 1) << " " << (i >> 1 & 1) << " " << (i >> 2 & 1) << "\n";
    o << "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nusemtl box\n";
    // six quads (1-based), counter-clockwise from outside
    for (const auto& f : {std::array{1, 3, 4, 2}, {5, 6, 8, 7}, {1, 2, 6, 5}, {3, 7, 8, 4}, {1, 5, 7, 3}, {2, 4, 8, 6}})
        o << "f " << f[0] << "/1 " << f[1] << "/2 " << f[2] << "/3 " << f[3] << "/4\n";
    return dir / "cube.obj";
}

scene::SceneData syntheticScene() {
    scene::SceneData sc;
    scene::MeshData m;
    for (int i = 0; i < 4; ++i) {
        scene::Vertex v{};
        v.position[0] = float(i * 10), v.position[1] = float(i % 2) * 5, v.position[2] = float(i * i);
        v.normal[2] = 1, v.uv[0] = i * 0.25f, v.uv[1] = 1 - i * 0.25f;
        m.vertices.push_back(v);
    }
    m.indices = {0, 1, 2, 0, 2, 3};
    m.submeshes = {{.firstIndex = 0, .indexCount = 3, .textureId = 42}, {.firstIndex = 3, .indexCount = 3}};
    m.transform[12] = 100, m.transform[14] = -50; // a translation the node keeps
    sc.meshes.push_back(m);
    scene::TextureData t;
    t.id = 42;
    t.mips.push_back({2, 1, {10, 20, 30, 255, 200, 100, 50, 128}});
    sc.textures.push_back(t);
    return sc;
}

glm::vec3 pos(const scene::Vertex& v) { return glm::make_vec3(v.position); }

const char* gameDir() { return std::getenv("OU_GAME_DIR"); }

} // namespace

TEST(Import, ObjCubeWithTexture) {
    const fs::path dir = scratch("obj");
    const auto m = importObj(writeCube(dir));
    EXPECT_EQ(m.model.mesh.indices.size(), 36u) << "six quads, two triangles each";
    ASSERT_EQ(m.model.mesh.submeshes.size(), 1u);
    ASSERT_EQ(m.model.textures.size(), 1u);
    EXPECT_EQ(m.model.mesh.submeshes[0].textureId, m.model.textures[0].id);
    EXPECT_EQ(m.model.textures[0].mips[0].data[0], 255) << "the map's first texel, red";
    EXPECT_EQ(m.files.size(), 3u) << "obj, mtl, png";
    // Y-up metres -> Z-up game units: OBJ (0, 1, 0) is 280 units up; (0, 0, 1) is -280 in y
    glm::vec3 lo(1e9f), hi(-1e9f);
    for (const auto& v : m.model.mesh.vertices) lo = glm::min(lo, pos(v)), hi = glm::max(hi, pos(v));
    EXPECT_EQ(lo, glm::vec3(0, -kGameUnitsPerMetre, 0));
    EXPECT_EQ(hi, glm::vec3(kGameUnitsPerMetre, 0, kGameUnitsPerMetre));
    // every face normal points out of the box (centre 140, -140, 140)
    const glm::vec3 c(140, -140, 140);
    const auto& mv = m.model.mesh.vertices;
    for (size_t i = 0; i < m.model.mesh.indices.size(); i += 3) {
        const glm::vec3 a = pos(mv[m.model.mesh.indices[i]]), b = pos(mv[m.model.mesh.indices[i + 1]]), d = pos(mv[m.model.mesh.indices[i + 2]]);
        EXPECT_GT(glm::dot(glm::cross(b - a, d - a), (a + b + d) / 3.f - c), 0) << "triangle " << i / 3;
    }
    EXPECT_FLOAT_EQ(mv[m.model.mesh.indices[0]].uv[1], 1.f) << "vt 0 0 is the bottom left: v flipped to 1";
}

TEST(Import, ObjRejectsBadIndices) {
    const fs::path dir = scratch("objbad");
    std::ofstream(dir / "bad.obj") << "v 0 0 0\nv 1 0 0\nf 1 2 3\n";
    EXPECT_THROW(importObj(dir / "bad.obj"), std::runtime_error);
}

TEST(Import, GltfExportImportRoundTrip) {
    const fs::path dir = scratch("gltf");
    const auto sc = syntheticScene();
    const auto x = exportGltf(sc, dir, "thing");
    ASSERT_EQ(x.files.size(), 3u) << ".gltf, .bin, one PNG";
    EXPECT_EQ(x.triangles, 2u);
    const auto m = importGltf(dir / "thing.gltf");
    const auto& in = sc.meshes[0];
    const glm::mat4 T = glm::make_mat4(in.transform);
    ASSERT_EQ(m.model.mesh.vertices.size(), 8u) << "one primitive per submesh, each with the mesh's vertices";
    for (size_t k = 0; k < 2; ++k)
        for (size_t i = 0; i < 4; ++i) {
            const auto& v = m.model.mesh.vertices[k * 4 + i];
            const glm::vec3 want(T * glm::vec4(pos(in.vertices[i]), 1));
            EXPECT_NEAR(glm::distance(pos(v), want), 0.f, 1e-3f) << i;
            EXPECT_FLOAT_EQ(v.uv[0], in.vertices[i].uv[0]);
            EXPECT_FLOAT_EQ(v.uv[1], in.vertices[i].uv[1]);
            EXPECT_NEAR(v.normal[2], 1.f, 1e-5f);
        }
    ASSERT_EQ(m.model.mesh.submeshes.size(), 2u);
    EXPECT_EQ(std::vector(m.model.mesh.indices.begin(), m.model.mesh.indices.begin() + 3), (std::vector<uint32_t>{0, 1, 2}));
    EXPECT_EQ(std::vector(m.model.mesh.indices.begin() + 3, m.model.mesh.indices.end()), (std::vector<uint32_t>{4, 6, 7}));
    ASSERT_EQ(m.model.textures.size(), 1u) << "the untextured submesh has no texture";
    EXPECT_EQ(m.model.textures[0].mips[0].data, sc.textures[0].mips[0].data) << "PNG round trip";
    EXPECT_EQ(m.model.mesh.submeshes[1].textureId, 0u);
}

TEST(Import, GlbAndDataUris) {
    const fs::path dir = scratch("glb");
    exportGltf(syntheticScene(), dir, "thing");
    // .gltf with the buffer as a data URI
    nlohmann::json j = nlohmann::json::parse(std::ifstream(dir / "thing.gltf"));
    std::ifstream bf(dir / "thing.bin", std::ios::binary);
    const std::vector<uint8_t> bin{std::istreambuf_iterator<char>(bf), {}};
    static const char* abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string b64;
    for (size_t i = 0; i < bin.size(); i += 3) {
        const uint32_t n = uint32_t(bin[i]) << 16 | (i + 1 < bin.size() ? bin[i + 1] << 8 : 0) | (i + 2 < bin.size() ? bin[i + 2] : 0);
        b64 += abc[n >> 18 & 63], b64 += abc[n >> 12 & 63];
        b64 += i + 1 < bin.size() ? abc[n >> 6 & 63] : '=', b64 += i + 2 < bin.size() ? abc[n & 63] : '=';
    }
    j["buffers"][0]["uri"] = "data:application/octet-stream;base64," + b64;
    std::ofstream(dir / "inline.gltf") << j.dump();
    EXPECT_EQ(importGltf(dir / "inline.gltf").model.mesh.indices.size(), 6u);
    // .glb: JSON chunk + BIN chunk
    j["buffers"][0].erase("uri");
    std::string text = j.dump();
    while (text.size() % 4) text += ' ';
    std::vector<uint8_t> body = bin;
    while (body.size() % 4) body.push_back(0);
    std::ofstream g(dir / "thing.glb", std::ios::binary);
    const auto u32 = [&](uint32_t v) { g.write(reinterpret_cast<const char*>(&v), 4); };
    g.write("glTF", 4), u32(2), u32(uint32_t(12 + 8 + text.size() + 8 + body.size()));
    u32(uint32_t(text.size())), u32(0x4E4F534A), g.write(text.data(), std::streamsize(text.size()));
    u32(uint32_t(body.size())), u32(0x004E4942), g.write(reinterpret_cast<const char*>(body.data()), std::streamsize(body.size()));
    g.close();
    const auto m = importGltf(dir / "thing.glb");
    EXPECT_EQ(m.model.mesh.indices.size(), 6u);
    EXPECT_EQ(m.model.textures.size(), 1u) << "the PNG next to the GLB";
}

TEST(Import, RegistryImportReimportRetexture) {
    const fs::path src = scratch("src"), project = scratch("project");
    const fs::path obj = writeCube(src);
    AssetRegistry r = AssetRegistry::load(project);
    const auto s = importModel(r, obj);
    EXPECT_EQ(s.key, "generated/meshes/cube");
    EXPECT_EQ(s.triangles, 12u);
    const auto pm = formats::readProjectMesh(project / s.file);
    EXPECT_EQ(pm.mesh.indices.size(), 36u);

    const AssetRegistry back = AssetRegistry::load(project);
    const auto& e = back.entries.at(s.key);
    EXPECT_EQ(e.kind, "model");
    EXPECT_EQ(e.sha256, sha256File(obj));
    EXPECT_EQ(e.sha256.size(), 64u);
    EXPECT_EQ(e.dependencies.size(), 3u);
    for (const auto& d : e.dependencies) EXPECT_TRUE(fs::exists(project / d)) << d;
    ASSERT_EQ(e.history.size(), 1u);
    EXPECT_EQ(e.history[0]["action"], "import");

    EXPECT_FALSE(sourceChanged(r, s.key));
    writeCube(src, 7); // the map changes: the OBJ itself does not
    std::ofstream(obj, std::ios::app) << "# edited\n";
    ASSERT_TRUE(sourceChanged(r, s.key));
    reimport(r, s.key);
    EXPECT_EQ(r.entries.at(s.key).history.back()["action"], "reimport");
    EXPECT_EQ(formats::readProjectMesh(project / s.file).textures.at(0).mips[0].data[0], 7) << "the new map";

    fs::remove_all(src); // gone: re-imported from the copy under assets/
    reimport(r, s.key);
    EXPECT_EQ(r.entries.at(s.key).history.size(), 3u);
    EXPECT_EQ(r.entries.at(s.key).source, obj.string());
    EXPECT_EQ(formats::readProjectMesh(project / s.file).mesh.indices.size(), 36u);

    const fs::path png = scratch("png") / "blue.png";
    ASSERT_TRUE(writePng(png, 1, 1, std::vector<uint8_t>{0, 0, 255, 255}));
    const auto t = importTexture(r, png);
    retexture(r, s.key, 0, t.key);
    const auto re = formats::readProjectMesh(project / s.file);
    ASSERT_EQ(re.textures.size(), 1u) << "the old map is no longer used";
    EXPECT_EQ(re.textures[0].mips[0].data, (std::vector<uint8_t>{0, 0, 255, 255}));
    EXPECT_EQ(r.entries.at(s.key).history.back()["action"], "retexture");
}

TEST(ImportReal, LaraExportsAndImportsBackToItsVertices) {
    if (!gameDir()) GTEST_SKIP() << "OU_GAME_DIR not set";
    const cdc::BigfileSet bf(gameDir());
    const auto sc = formats::loadDrmScene(bf, "pc-w\\lara.drm");
    const fs::path project = scratch("lara");
    AssetRegistry r = AssetRegistry::load(project);
    const auto x = exportModel(r, sc, "pc-w\\lara.drm");
    EXPECT_GE(x.joints, 20u);
    EXPECT_GE(x.textures, 1u);
    const auto m = importGltf(x.files.front());
    // the import lists every exported primitive's vertices in mesh order
    std::vector<glm::vec3> want;
    size_t tris = 0;
    for (const auto& mesh : sc.meshes) {
        const glm::mat4 T = glm::make_mat4(mesh.transform);
        const size_t prims = std::max<size_t>(1, std::ranges::count_if(mesh.submeshes, [](const scene::SubMesh& s) { return s.indexCount > 0; }));
        for (size_t k = 0; k < prims; ++k)
            for (const auto& v : mesh.vertices) want.push_back(mesh.skin.empty() ? glm::vec3(T * glm::vec4(pos(v), 1)) : pos(v));
        tris += mesh.indices.size() / 3;
    }
    ASSERT_EQ(m.model.mesh.vertices.size(), want.size());
    float worst = 0;
    for (size_t i = 0; i < want.size(); ++i) worst = std::max(worst, glm::distance(pos(m.model.mesh.vertices[i]), want[i]));
    EXPECT_LT(worst, 0.01f) << "game units";
    EXPECT_EQ(m.model.mesh.indices.size() / 3, tris);
    const auto t = std::ranges::find(sc.textures, std::stoul(x.files[2].stem().string().substr(5)), &scene::TextureData::id);
    ASSERT_NE(t, sc.textures.end());
    EXPECT_EQ(loadImage(x.files[2])->mips[0].data, textureRgba(*t)) << "PNG export of the decoded texture";
    ASSERT_EQ(r.entries.at("generated/export/lara").products.size(), x.files.size());
}
