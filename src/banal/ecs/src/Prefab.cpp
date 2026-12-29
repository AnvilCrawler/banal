// banal/ecs/src/Prefab.cpp — prefab asset load/save/capture (spec 05).
#include <banal/ecs/Prefab.hpp>

#include <banal/ecs/FileUtil.hpp>
#include <banal/ecs/Scene.hpp>
#include <banal/ecs/SceneSerializer.hpp>

#include <utility>

namespace banal::ecs {
namespace {

std::string ErrorOr(std::string* outError, const std::string& message) {
    if (outError != nullptr) {
        *outError = message;
    }
    return message;
}

// Prefab nesting is out of scope for 1.0: a captured node becomes the source,
// so any instance tag it carried has to go, recursively.
void StripPrefabInstance(Json& node) {
    if (!node.isObject()) {
        return;
    }
    if (node["components"].isObject()) {
        const Json components = node["components"];
        Json rebuilt(std::map<std::string, Json>{});
        for (const auto& [name, values] : components.asObject()) {
            if (name != "PrefabInstance") {
                rebuilt.set(name, values);
            }
        }
        node.set("components", rebuilt);
    }
    if (node["children"].isArray()) {
        Json children(std::vector<Json>{});
        for (const Json& child : node["children"].asArray()) {
            Json copy = child;
            StripPrefabInstance(copy);
            children.push_back(std::move(copy));
        }
        node.set("children", children);
    }
}

std::size_t CountNodesIn(const Json& node) {
    if (!node.isObject()) {
        return 0;
    }
    std::size_t total = 1;
    if (node["children"].isArray()) {
        for (const Json& child : node["children"].asArray()) {
            total += CountNodesIn(child);
        }
    }
    return total;
}

std::string RootName(const Json& root) {
    const Json name = root["components"]["Name"]["value"];
    return name.isString() ? name.asString() : std::string("Prefab");
}

} // namespace

const std::string& Prefab::GetName() const {
    static const std::string s_empty;
    if (!m_document.isObject()) {
        return s_empty;
    }
    // Must stay a reference into m_document: `const Json name = ...` would copy
    // and hand back a dangling string.
    const Json& name = m_document["name"];
    return name.isString() ? name.asString() : s_empty;
}

void Prefab::SetName(const std::string& name) {
    if (!m_document.isObject()) {
        m_document = Json(std::map<std::string, Json>{});
    }
    m_document.set("name", Json(name));
    // Keep the captured root's Name component in step, so an instantiated
    // prefab reads the same in the hierarchy panel as the asset is titled.
    if (m_document["root"].isObject() && m_document["root"]["components"].isObject()) {
        Json& components = m_document["root"]["components"];
        Json nameComponent = components["Name"];
        if (!nameComponent.isObject()) {
            nameComponent = Json(std::map<std::string, Json>{});
        }
        nameComponent.set("value", Json(name));
        components.set("Name", nameComponent);
    }
}

i32 Prefab::GetVersion() const {
    const Json version = m_document["version"];
    return version.isInt() ? static_cast<i32>(version.asInt()) : 0;
}

const Json& Prefab::GetRootNode() const {
    static const Json s_null;
    const Json& root = m_document["root"];
    return root.isObject() ? root : s_null;
}

std::size_t Prefab::CountNodes() const { return CountNodesIn(GetRootNode()); }

Ref<Prefab> Prefab::Capture(const Scene& scene, Entity root, const std::string& assetPath) {
    if (!scene.IsAlive(root)) {
        ErrorOr(nullptr, "capture root is not alive");
        bs_warn("Prefab::Capture: root entity is not alive");
        return nullptr;
    }

    Json node = SceneSerializer::BuildNode(scene, root);
    StripPrefabInstance(node);

    Json document(std::map<std::string, Json>{});
    document.set("format", Json(std::string(kFormat)));
    document.set("version", Json(static_cast<i64>(kCurrentVersion)));
    document.set("name", Json(RootName(node)));
    document.set("assetPath", Json(assetPath));
    document.set("root", node);

    bs_info("Prefab::Capture: '" + assetPath + "' captured " +
            std::to_string(CountNodesIn(node)) + " node(s)");
    return Ref<Prefab>::Create(std::move(document), assetPath);
}

Ref<Prefab> Prefab::Parse(const std::string& text, const std::string& assetPath,
                          std::string* outError) {
    Json document(nullptr);
    try {
        document = Json::parse(text);
    } catch (const std::exception& error) {
        ErrorOr(outError, std::string("prefab is not valid JSON: ") + error.what());
        return nullptr;
    }
    if (!document.isObject() || !document["root"].isObject()) {
        ErrorOr(outError, "prefab has no 'root' node");
        return nullptr;
    }
    if (document["format"].isString() && document["format"].asString() != kFormat) {
        ErrorOr(outError, std::string("not a ") + kFormat + " file");
        return nullptr;
    }
    if (document["version"].isInt() &&
        document["version"].asInt() > static_cast<i64>(kCurrentVersion)) {
        ErrorOr(outError, "prefab version " + std::to_string(document["version"].asInt()) +
                              " is newer than this build supports");
        return nullptr;
    }

    // Older or hand-written assets may omit the header or the title; fill them
    // in so the editor always has something to show.
    if (!document["format"].isString()) {
        document.set("format", Json(std::string(kFormat)));
    }
    if (!document["version"].isInt()) {
        document.set("version", Json(static_cast<i64>(kCurrentVersion)));
    }
    if (!document["name"].isString()) {
        document.set("name", Json(RootName(document["root"])));
    }
    if (!document["assetPath"].isString() && !assetPath.empty()) {
        document.set("assetPath", Json(assetPath));
    }
    return Ref<Prefab>::Create(std::move(document), assetPath);
}

Ref<Prefab> Prefab::LoadFromFile(const std::string& path, std::string* outError) {
    std::string text;
    if (!file::ReadAllText(path, text)) {
        ErrorOr(outError, "could not read '" + path + "'");
        return nullptr;
    }
    Ref<Prefab> prefab = Parse(text, path, outError);
    if (prefab != nullptr && prefab->GetAssetPath().empty()) {
        prefab->SetAssetPath(path);
    }
    if (prefab != nullptr && outError != nullptr) {
        outError->clear();
    }
    return prefab;
}

bool Prefab::SaveToFile(const std::string& path, std::string* outError) const {
    if (!IsValid()) {
        ErrorOr(outError, "prefab is empty");
        return false;
    }
    const std::string target = path.empty() ? m_assetPath : path;
    if (target.empty()) {
        ErrorOr(outError, "prefab has no path to save to");
        return false;
    }
    if (!file::WriteAllText(target, Dump())) {
        ErrorOr(outError, "could not write '" + target + "'");
        return false;
    }
    return true;
}

std::string Prefab::Dump() const { return m_document.dump(); }

} // namespace banal::ecs
