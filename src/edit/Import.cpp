// Import / export pipeline (Import.hpp).
#include "edit/Import.hpp"

#include "edit/Project.hpp"

#include <openssl/evp.h>

#include <algorithm>
#include <set>
#include <chrono>
#include <format>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace ou::edit {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error(what); }

std::string now() { return std::format("{:%FT%TZ}", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now())); }

std::string rel(const AssetRegistry& r, const fs::path& p) { return fs::relative(p, r.project()).generic_string(); }

std::string lower(std::string s) {
    std::ranges::transform(s, s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// Copies the files an import read to assets/imported/<name>/, keeping their layout below the source's directory
// (files outside it are flattened), so the copy imports alike. Returns the copies, project-relative.
std::vector<std::string> copySources(const AssetRegistry& r, const std::vector<fs::path>& files, const std::string& name) {
    const fs::path dir = r.project() / "assets" / "imported" / name;
    fs::remove_all(dir);
    fs::create_directories(dir);
    const fs::path base = files.front().parent_path();
    std::vector<std::string> out;
    for (const auto& f : files) {
        fs::path sub = fs::relative(f, base);
        if (sub.empty() || *sub.begin() == "..") sub = f.filename();
        const fs::path to = dir / sub;
        fs::create_directories(to.parent_path());
        if (!fs::exists(to)) fs::copy_file(f, to);
        const std::string s = rel(r, to);
        if (std::ranges::find(out, s) == out.end()) out.push_back(s);
    }
    return out;
}

json frameJson(const ImportFrame& f) { return {{"scale", f.scale}, {"yUp", f.yUp}, {"flipV", f.flipV}}; }
ImportFrame frameFrom(const json& j) {
    ImportFrame f;
    f.scale = j.value("scale", f.scale), f.yUp = j.value("yUp", f.yUp), f.flipV = j.value("flipV", f.flipV);
    return f;
}

// "pc-w\\lara.drm#section 3" -> "lara" (original ids use backslashes)
std::string stemOf(const std::string& assetId) {
    std::string s = assetId.substr(0, assetId.find('#'));
    s = s.substr(s.find_last_of("\\/") == std::string::npos ? 0 : s.find_last_of("\\/") + 1);
    return s.substr(0, s.find('.'));
}

void record(RegistryEntry& e, const std::string& action, const std::string& note = {}) {
    json h = {{"time", now()}, {"action", action}};
    if (!e.sha256.empty()) h["sha256"] = e.sha256;
    if (!note.empty()) h["note"] = note;
    e.history.push_back(std::move(h));
}

} // namespace

std::string sha256File(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) fail(p.string() + ": cannot read");
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr);
    std::vector<char> buf(1 << 16);
    while (f) {
        f.read(buf.data(), std::streamsize(buf.size()));
        EVP_DigestUpdate(ctx, buf.data(), size_t(f.gcount()));
    }
    unsigned char md[32];
    unsigned len = 0;
    EVP_DigestFinal_ex(ctx, md, &len);
    EVP_MD_CTX_free(ctx);
    std::string hex;
    for (unsigned i = 0; i < len; ++i) hex += std::format("{:02x}", md[i]);
    return hex;
}

std::string assetName(std::string_view wanted) {
    std::string s;
    for (const char c : wanted) s += std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.' ? c : '_';
    while (!s.empty() && s.front() == '.') s.erase(0, 1); // no hidden files, no ".."
    return s.empty() ? "asset" : s;
}

AssetRegistry AssetRegistry::load(const fs::path& project) {
    AssetRegistry r;
    r.project_ = project;
    std::ifstream f(project / kFile);
    if (!f) return r;
    try {
        const json j = json::parse(f);
        if (j.value("schema", "") != "ou-editor-assets") fail("not an ou-editor-assets document");
        if (j.value("version", 0) > 1) fail("version " + std::to_string(j.value("version", 0)) + " is newer than this editor reads");
        for (const auto& [k, e] : j.at("entries").items()) {
            RegistryEntry x;
            x.kind = e.at("kind"), x.source = e.at("source"), x.sha256 = e.value("sha256", "");
            x.settings = e.value("settings", json::object());
            x.dependencies = e.value("dependencies", std::vector<std::string>{});
            x.products = e.value("products", std::vector<std::string>{});
            x.history = e.value("history", std::vector<json>{});
            r.entries[k] = std::move(x);
        }
    } catch (const json::exception& e) {
        fail((project / kFile).string() + ": " + e.what());
    }
    return r;
}

void AssetRegistry::save() const {
    json j = {{"schema", "ou-editor-assets"}, {"version", 1}, {"entries", json::object()}};
    for (const auto& [k, e] : entries)
        j["entries"][k] = {{"kind", e.kind}, {"source", e.source}, {"sha256", e.sha256}, {"settings", e.settings},
                           {"dependencies", e.dependencies}, {"products", e.products}, {"history", e.history}};
    fs::create_directories(project_ / "assets");
    writeAtomic(project_ / kFile, j.dump(2) + "\n");
}

ImportSummary importModel(AssetRegistry& r, const fs::path& source, ImportFrame frame, std::string name) {
    const std::string ext = lower(source.extension().string());
    if (ext != ".gltf" && ext != ".glb" && ext != ".obj") fail(source.string() + ": models import from .gltf, .glb or .obj");
    ImportedModel m = ext == ".obj" ? importObj(source, frame) : importGltf(source, frame);
    if (ext == ".obj") frame.flipV = true;
    name = assetName(name.empty() ? source.stem().string() : name);
    const fs::path out = r.project() / "generated" / "meshes" / (name + ".oumesh");
    fs::create_directories(out.parent_path());
    formats::writeProjectMesh(out, m.model);
    const std::string key = "generated/meshes/" + name;
    RegistryEntry& e = r.entries[key];
    const bool again = !e.history.empty();
    e.kind = "model", e.source = fs::absolute(source).lexically_normal().string(), e.sha256 = sha256File(source);
    e.settings = frameJson(frame);
    e.dependencies = copySources(r, m.files, name);
    e.products = {rel(r, out)};
    record(e, again ? "reimport" : "import");
    r.save();
    ImportSummary s{key, rel(r, out), m.model.mesh.vertices.size(), m.model.mesh.indices.size() / 3, m.model.mesh.submeshes.size(),
                    m.model.textures.size(), std::move(m.warnings)};
    return s;
}

ImportSummary importTexture(AssetRegistry& r, const fs::path& source, std::string name) {
    std::string why;
    const auto t = loadImage(source, &why);
    if (!t) fail(source.string() + ": " + why);
    name = assetName(name.empty() ? source.stem().string() : name);
    const fs::path out = r.project() / "generated" / "textures" / (name + ".png");
    fs::create_directories(out.parent_path());
    if (!writePng(out, t->mips[0].width, t->mips[0].height, t->mips[0].data)) fail(out.string() + ": cannot write");
    const std::string key = "generated/textures/" + name;
    RegistryEntry& e = r.entries[key];
    const bool again = !e.history.empty();
    e.kind = "texture", e.source = fs::absolute(source).lexically_normal().string(), e.sha256 = sha256File(source);
    e.settings = {{"width", t->mips[0].width}, {"height", t->mips[0].height}};
    e.dependencies = copySources(r, {source}, name);
    e.products = {rel(r, out)};
    record(e, again ? "reimport" : "import");
    r.save();
    return {key, rel(r, out), 0, 0, 0, 1, {}};
}

std::optional<std::string> sourceChanged(const AssetRegistry& r, const std::string& key) {
    const auto it = r.entries.find(key);
    if (it == r.entries.end() || it->second.kind == "export" || !fs::exists(it->second.source)) return std::nullopt;
    std::string sha = sha256File(it->second.source);
    if (sha == it->second.sha256) return std::nullopt;
    return sha;
}

ImportSummary reimport(AssetRegistry& r, const std::string& key) {
    const auto it = r.entries.find(key);
    if (it == r.entries.end()) fail("no registry entry " + key);
    const RegistryEntry e = it->second;
    if (e.kind == "export") fail(key + " is an export: export the original again");
    fs::path src = e.source;
    if (!fs::exists(src)) { // the copy under assets/ (its first file is the source)
        if (e.dependencies.empty()) fail(e.source + " is gone and no copy was kept");
        const fs::path copy = r.project() / e.dependencies.front();
        const fs::path keep = r.project() / ".cache" / "reimport" / copy.filename(); // copySources clears that directory
        fs::remove_all(keep.parent_path());
        fs::create_directories(keep.parent_path());
        for (const auto& d : e.dependencies) {
            const fs::path to = keep.parent_path() / fs::relative(r.project() / d, copy.parent_path());
            fs::create_directories(to.parent_path());
            fs::copy_file(r.project() / d, to, fs::copy_options::overwrite_existing);
        }
        src = keep;
    }
    const std::string name = fs::path(key).filename().string();
    ImportSummary s = e.kind == "texture" ? importTexture(r, src, name) : importModel(r, src, frameFrom(e.settings), name);
    if (src != fs::path(e.source)) { // keep the original source on record
        r.entries[key].source = e.source;
        r.entries[key].history.back()["note"] = "source gone: re-imported from the copy under assets/";
        r.save();
    }
    return s;
}

void retexture(AssetRegistry& r, const std::string& model, size_t submesh, const std::string& texture) {
    const auto m = r.entries.find(model), t = r.entries.find(texture);
    if (m == r.entries.end() || m->second.kind != "model") fail(model + " is not an imported model");
    if (t == r.entries.end() || t->second.kind != "texture") fail(texture + " is not an imported texture");
    const fs::path meshFile = r.project() / m->second.products.at(0);
    formats::ProjectMesh pm;
    try {
        pm = formats::readProjectMesh(meshFile);
    } catch (const cdc::FormatError& e) {
        fail(e.what());
    }
    if (submesh >= pm.mesh.submeshes.size()) fail(model + " has no submesh " + std::to_string(submesh));
    std::string why;
    auto img = loadImage(r.project() / t->second.products.at(0), &why);
    if (!img) fail(why);
    // back to file form: mip 0 only, ids 1..n
    std::map<uint32_t, uint32_t> ids;
    for (auto& tex : pm.textures) {
        tex.mips.resize(1);
        ids[tex.id] = uint32_t(ids.size() + 1), tex.id = ids[tex.id];
    }
    for (auto& s : pm.mesh.submeshes) s.textureId = s.textureId ? ids.at(s.textureId) : 0;
    img->id = uint32_t(pm.textures.size() + 1);
    pm.textures.push_back(std::move(*img));
    pm.mesh.submeshes[submesh].textureId = pm.textures.back().id;
    std::erase_if(pm.textures, [&](const scene::TextureData& x) { // textures no submesh uses any more
        return std::ranges::none_of(pm.mesh.submeshes, [&](const scene::SubMesh& s) { return s.textureId == x.id; });
    });
    formats::writeProjectMesh(meshFile, pm);
    auto& deps = m->second.dependencies;
    for (const auto& d : t->second.products)
        if (std::ranges::find(deps, d) == deps.end()) deps.push_back(d);
    record(m->second, "retexture", "submesh " + std::to_string(submesh) + " <- " + texture);
    r.save();
}

ExportResult exportModel(AssetRegistry& r, const scene::SceneData& sc, const std::string& assetId, std::string name) {
    name = assetName(name.empty() ? stemOf(assetId) : name);
    const fs::path dir = r.project() / "generated" / "export" / name;
    fs::remove_all(dir);
    fs::create_directories(dir);
    ExportResult x = exportGltf(sc, dir, name);
    RegistryEntry& e = r.entries["generated/export/" + name];
    e.kind = "export", e.source = assetId, e.sha256.clear(), e.settings = {{"format", "gltf"}};
    e.dependencies.clear(), e.products.clear();
    for (const auto& f : x.files) e.products.push_back(rel(r, f));
    record(e, "export", std::to_string(x.meshes) + " meshes, " + std::to_string(x.triangles) + " triangles");
    r.save();
    return x;
}

fs::path exportTexture(AssetRegistry& r, const scene::TextureData& t, const std::string& assetId, size_t mip, std::string name) {
    name = assetName(name.empty() ? stemOf(assetId) + "_" + std::to_string(t.id) : name);
    const auto px = textureRgba(t, mip);
    if (px.empty()) fail("texture " + std::to_string(t.id) + " has no mip " + std::to_string(mip));
    const fs::path out = r.project() / "generated" / "export" / (name + ".png");
    fs::create_directories(out.parent_path());
    if (!writePng(out, t.mips[mip].width, t.mips[mip].height, px)) fail(out.string() + ": cannot write");
    RegistryEntry& e = r.entries["generated/export/" + name];
    e.kind = "export", e.source = assetId, e.sha256.clear(), e.settings = {{"format", "png"}, {"mip", mip}};
    e.products = {rel(r, out)};
    record(e, "export", std::to_string(t.mips[mip].width) + " x " + std::to_string(t.mips[mip].height));
    r.save();
    return out;
}

std::vector<std::string> unusedModels(const AssetRegistry& r, const Project& p) {
    std::set<std::string> used;
    for (const auto& [unit, d] : p.documents())
        for (const auto& [key, rec] : d.section("meshes").items()) used.insert(rec.value("asset", std::string()));
    // Saved variants (variants/<name>.ou-level.json, LevelFiles.hpp) place meshes too; an unreadable one keeps every
    // mesh (nothing is deleted on a guess).
    std::error_code ec;
    for (const auto& f : fs::directory_iterator(p.dir() / "variants", ec)) {
        if (!f.path().string().ends_with(".ou-level.json")) continue;
        std::ifstream in(f.path());
        const json v = json::parse(in, nullptr, false);
        if (v.is_discarded()) return {};
        for (const auto& [key, rec] : v.value("document", json::object()).value("meshes", json::object()).items())
            if (rec.is_object()) used.insert(rec.value("asset", std::string()));
    }
    std::vector<std::string> out;
    for (const auto& [key, e] : r.entries)
        if (e.kind == "model" && std::ranges::none_of(e.products, [&](const std::string& f) { return used.contains(f); })) out.push_back(key);
    return out;
}

void removeEntry(AssetRegistry& r, const std::string& key) {
    const auto it = r.entries.find(key);
    if (it == r.entries.end()) throw std::runtime_error("no asset " + key);
    std::error_code ec;
    for (const auto& f : it->second.products) fs::remove(r.project() / f, ec);
    for (const auto& f : it->second.dependencies) fs::remove(r.project() / f, ec);
    for (const auto& f : it->second.dependencies) // the copies' folder (assets/imported/<name>/) once empty
        if (const fs::path d = (r.project() / f).parent_path(); fs::is_empty(d, ec)) fs::remove(d, ec);
    r.entries.erase(it);
    r.save();
}

} // namespace ou::edit
